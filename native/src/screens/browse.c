/* SPDX-License-Identifier: GPL-3.0-only */
/* Films and Series: the focused title at the top, a strip of filters, and every title of that kind in a grid. Cavea
   filters and sorts; the grid asks for more as it is scrolled. Sorted by IMDb, Cavea puts the titles without a score
   first: the ones with a score are asked for, then that first part after them. */
#include "screens/screens.h"
#include "screens/common.h"
#include "screens/tabs.h"
#include "core/app.h"
#include "core/cavea.h"
#include "core/hit.h"
#include "core/keys.h"
#include "core/store.h"
#include "core/tr.h"
#include "ui/gfx.h"
#include "ui/glass.h"
#include "ui/icon.h"
#include "ui/img.h"
#include "ui/text.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LEFT 100.0f
#define COLS 7
#define PW 221.0f
#define PH 327.0f
#define GAP 28.0f
#define STEP (PH + GAP)
#define HERO_Y 150.0f
#define FILT_Y 424.0f
#define FILT_H 56.0f
#define FILT_GAP 12.0f
#define GRID_Y 516.0f
#define CLIP_Y (GRID_Y - 18) /* (the focused poster grows past its place) */
#define PAGE_N (COLS * 6)
#define REST 0.2f /* a title passed over: its banner is not asked for */
#define RETRY 4.0f

enum { F_GENRE, F_COUNTRY, F_DUB, F_ACCESS, F_SORT, F_N, F_RESET = F_N };
typedef struct { const char *v, *lb; } Fixed;
static const Fixed ACCESS[] = { { "AVOD", "Free" }, { "SVOD", "Subscription" }, { "EST", "Buy" } };
static const Fixed SORT[] = { { "newest", "Newest" }, { "date", "Release year" }, { "rating", "Top rated" }, { "imdb", "IMDb" } };

#define MENU_N 80

typedef struct {
  const char *type;
  CvTitle *items; int n, cap;
  int total;           /* the titles the filters leave, -1 unknown */
  int got, scored;     /* asked for so far (of this part); IMDb: how many have a score, -1 that part not read yet */
  int loading, fresh /* the answer replaces what is shown */, failed, done;
  float retry;
  unsigned gen;
  char sel[F_N][40];   /* what each filter is set to, "" all */
  CvOptions *opt; int optAsked, optWait;
  int grid;            /* the focus: on the titles, else on the filters */
  int fcol, idx;
  Tween y, fade, dim, glide, glideW, pill;
  float stretch, lastX;
  char banner[256]; double restAt; int restIdx;
  Nudge nudge;
  int menu /* the open filter, -1 none */; UiMenu m;
  char lang[8]; int signedIn;
} Br;
static Br B[2] = { { .type = "movie", .menu = -1 }, { .type = "series", .menu = -1 } };
static Br *page(void) { return &B[app_screen() == SCR_SERIES]; }

/* ---- what the filters offer ---- */
typedef struct { const char *v, *lb; } Opt;
static int options(const Br *b, int f, Opt *o) {
  int n = 0;
  if (f == F_SORT) { for (int i = 0; i < 4; i++) o[n++] = (Opt){ SORT[i].v, tr(SORT[i].lb) }; return n; }
  o[n++] = (Opt){ "", tr("All") };
  if (!b->opt) return n;
  if (f == F_ACCESS) {
    const int has[] = { b->opt->free, b->opt->subscription, b->opt->buy };
    for (int i = 0; i < 3; i++) if (has[i]) o[n++] = (Opt){ ACCESS[i].v, tr(ACCESS[i].lb) };
    return n;
  }
  const CvOption *a = f == F_GENRE ? b->opt->genres : f == F_COUNTRY ? b->opt->countries : b->opt->dubs;
  int an = f == F_GENRE ? b->opt->ngenres : f == F_COUNTRY ? b->opt->ncountries : b->opt->ndubs;
  for (int i = 0; i < an && n < MENU_N; i++) o[n++] = (Opt){ a[i].id, a[i].name };
  return n;
}
static int chosen(const Br *b, int f, const Opt *o, int n) { for (int i = 0; i < n; i++) if (!strcmp(o[i].v, b->sel[f])) return i; return 0; }
static const char *filter_name(int f) {
  return f == F_GENRE ? tr("Genre") : f == F_COUNTRY ? tr("Country") : f == F_DUB ? tr("Dubbing") : f == F_ACCESS ? tr("Access") : tr("Sort");
}
static int filtered(const Br *b) { for (int f = 0; f < F_SORT; f++) if (b->sel[f][0]) return 1; return 0; }
static int nfilters(const Br *b) { return F_N + filtered(b); } /* (Reset last, once there is something to reset) */

/* ---- the titles ---- */
static void ask(Br *b);
static void options_done(CvOptions *o, void *ud) {
  uintptr_t u = (uintptr_t)ud; Br *b = &B[u & 1];
  if ((int)(u >> 1) != b->optAsked) { cavea_options_free(o); return; }
  b->opt = o; b->optWait = 0;
}
/* asked once the first titles are in, and again with the next ones if it failed */
static void ask_options(Br *b) {
  if (b->opt || b->optWait) return;
  b->optWait = 1; cavea_options(b->type, options_done, (void *)((uintptr_t)++b->optAsked << 1 | (uintptr_t)(b - B)));
}
static void listed(CvTitle *items, int n, int total, void *ud) {
  uintptr_t u = (uintptr_t)ud; Br *b = &B[u & 1];
  if ((unsigned)(u >> 1) != (b->gen & 0x7fffffffu)) { free(items); return; }
  b->loading = 0;
  if (items) ask_options(b);
  if (!items) { if (b->fresh) b->failed = 1; else b->retry = RETRY; return; }
  if (b->fresh) { b->fresh = 0; b->n = 0; b->idx = 0; b->restIdx = -1; tween_set(&b->y, 0); }
  int imdb = !strcmp(b->sel[F_SORT], "imdb"), take = n, scoredPart = imdb && b->scored < 0, end;
  if (scoredPart || !imdb) end = !n || b->got + n >= total;
  else { /* the part without a score: up to where the ones with one begin */
    int left = total - b->scored - b->got;
    if (take > left) take = left > 0 ? left : 0;
    end = !n || b->got + take >= total - b->scored;
  }
  if (!scoredPart) b->total = total;
  if (b->n + take > b->cap) { b->cap = b->n + take + 128; b->items = realloc(b->items, sizeof *b->items * b->cap); }
  if (take) memcpy(b->items + b->n, items, sizeof *items * take);
  free(items);
  b->n += take; b->got += take;
  if (end && scoredPart) { b->scored = total; b->got = 0; } else if (end) b->done = 1;
  ask(b);
}
static void fetch(Br *b) {
  int imdb = !strcmp(b->sel[F_SORT], "imdb");
  CvQuery q = { .type = b->type, .genre = b->sel[F_GENRE], .country = b->sel[F_COUNTRY], .dub = b->sel[F_DUB], .access = b->sel[F_ACCESS],
                .order = b->sel[F_SORT], .scored = imdb && b->scored < 0, .offset = b->got, .limit = PAGE_N };
  b->loading = 1; b->failed = 0; b->retry = 0;
  cavea_list(&q, listed, (void *)((uintptr_t)(b->gen & 0x7fffffffu) << 1 | (uintptr_t)(b - B)));
}
/* more of them while the focus is within three rows of the end */
static void ask(Br *b) { if (!b->loading && !b->done && !b->failed && b->retry <= 0 && b->idx / COLS + 3 >= (b->n + COLS - 1) / COLS) fetch(b); }
static void restart(Br *b) { b->gen++; b->got = 0; b->scored = -1; b->done = 0; b->fresh = 1; b->grid = 0; fetch(b); }
static void enter(const void *params) {
  (void)params;
  Br *b = page(); b->menu = -1;
  if (b->lang[0] && (strcmp(b->lang, store_get("contentLang", "en")) || b->signedIn != cavea_signed_in())) { /* another language, signed in or out (the badges) */
    cavea_options_free(b->opt); b->opt = NULL; b->optWait = 0; b->optAsked++; b->lang[0] = 0; b->n = 0; b->banner[0] = 0;
  }
  if (b->lang[0]) { if (b->failed) fetch(b); return; }
  snprintf(b->lang, sizeof b->lang, "%s", store_get("contentLang", "en")); b->signedIn = cavea_signed_in();
  if (!b->sel[F_SORT][0]) snprintf(b->sel[F_SORT], sizeof b->sel[F_SORT], "%s", SORT[0].v);
  b->total = -1; tween_set(&b->dim, 1); tween_set(&b->fade, 0);
  restart(b);
}

/* ---- the filters' menu ---- */
static void menu_open(Br *b, int f) {
  Opt o[MENU_N]; int n = options(b, f, o);
  b->menu = f; ui_menu_open(&b->m, n, chosen(b, f, o, n));
}
static void set(Br *b, int f, const char *v) {
  if (!strcmp(b->sel[f], v)) return;
  snprintf(b->sel[f], sizeof b->sel[f], "%s", v);
  if (f != F_SORT) b->total = -1;
  restart(b);
}
static void menu_pick(Br *b) {
  Opt o[MENU_N]; int n = options(b, b->menu, o), f = b->menu;
  b->menu = -1;
  if (b->m.i < n) set(b, f, o[b->m.i].v);
}
static void reset(Br *b) {
  for (int f = 0; f < F_SORT; f++) b->sel[f][0] = 0;
  b->total = -1; b->fcol = 0; restart(b);
}
static void menu_key(Br *b, int k) {
  Opt o[MENU_N]; int n = options(b, b->menu, o);
  switch (k) {
  case K_UP: case K_DOWN: if (!ui_menu_move(&b->m, n, k == K_DOWN ? 1 : -1)) nudge_start(&b->nudge, k); return;
  case K_OK: menu_pick(b); return;
  case K_BACK: b->menu = -1; return;
  case K_LEFT: case K_RIGHT: { /* closed, and on to the next one */
    b->menu = -1; int c = b->fcol + (k == K_RIGHT ? 1 : -1);
    if (c >= 0 && c < nfilters(b)) b->fcol = c; else nudge_start(&b->nudge, k);
    return;
  }
  default: return;
  }
}

/* ---- keys and the pointer ---- */
static void scroll(Br *b) { tween_to(&b->y, (float)(b->idx / COLS), 0.4f, EASE_ROW); }
static void filter_ok(Br *b) { if (b->fcol == F_RESET) reset(b); else menu_open(b, b->fcol); }
static int key(int k) {
  Br *b = page();
  if (b->menu >= 0) { menu_key(b, k); return 1; }
  if (tabs_on()) return tabs_key(k);
  if (!b->grid) {
    switch (k) {
    case K_LEFT: if (b->fcol > 0) b->fcol--; else nudge_start(&b->nudge, k); return 1;
    case K_RIGHT: if (b->fcol < nfilters(b) - 1) b->fcol++; else nudge_start(&b->nudge, k); return 1;
    case K_UP: tabs_focus(); return 1;
    case K_DOWN: if (b->failed || (b->n && !b->fresh)) { b->grid = 1; scroll(b); } else nudge_start(&b->nudge, k); return 1;
    case K_OK: filter_ok(b); return 1;
    default: return 0;
    }
  }
  if (b->failed && b->fresh) { /* (the focus is on Try again) */
    if (k == K_OK) { fetch(b); b->grid = 0; return 1; }
    if (k == K_UP) { b->grid = 0; return 1; }
    return 0;
  }
  int row = b->idx / COLS, col = b->idx % COLS;
  switch (k) {
  case K_LEFT: if (col > 0) b->idx--; else nudge_start(&b->nudge, k); break;
  case K_RIGHT: if (col < COLS - 1 && b->idx < b->n - 1) b->idx++; else nudge_start(&b->nudge, k); break;
  case K_UP: if (!row) { b->grid = 0; return 1; } b->idx -= COLS; break;
  case K_DOWN:
    if (row == (b->n - 1) / COLS) { if (b->done) nudge_start(&b->nudge, k); break; }
    b->idx = b->idx + COLS < b->n ? b->idx + COLS : b->n - 1; break;
  case K_OK: if (b->idx < b->n) app_go(SCR_TITLE, &b->items[b->idx]); return 1;
  case K_BACK: if (!b->idx) return 0; b->idx = 0; break;
  default: return 0;
  }
  scroll(b); ask(b);
  return 1;
}
static void ptr_card(int i, int u) { (void)u; Br *b = page(); if (i < b->n) { tabs_off(); b->grid = 1; b->idx = i; } }
static void ptr_filter(int f, int u) { (void)u; Br *b = page(); tabs_off(); b->grid = 0; b->fcol = f; }
static void ptr_retry(int a, int u) { (void)a; (void)u; tabs_off(); page()->grid = 1; }
static void ptr_opt(int i, int u) { (void)u; page()->m.i = i; } /* (nothing scrolls under the hand) */
static void ptr_close(int a, int u) { (void)a; (void)u; page()->menu = -1; }

static void tick(float dt) {
  Br *b = page();
  tabs_tick(dt);
  if (page() != b) return; /* (another page opened) */
  tween_tick(&b->y, dt); tween_tick(&b->fade, dt); tween_tick(&b->dim, dt); tween_tick(&b->glide, dt); tween_tick(&b->glideW, dt); tween_tick(&b->pill, dt);
  ui_menu_tick(&b->m, dt); nudge_tick(&b->nudge, dt);
  lglass_stretch(&b->stretch, &b->lastX, b->glide.v, dt);
  if (b->retry > 0 && (b->retry -= dt) <= 0) ask(b);
  tween_to(&b->dim, b->fresh ? 0.25f : 1, 0.2f, EASE_CSS_EASE);
  if (b->n && !b->fresh && b->idx < b->n) {
    if (b->restIdx != b->idx) { b->restAt = b->restIdx < 0 ? 0 : app_now() + REST; b->restIdx = b->idx; }
    const char *u = b->items[b->idx].banner;
    if (strcmp(u, b->banner) && app_now() >= b->restAt) { snprintf(b->banner, sizeof b->banner, "%s", u); tween_set(&b->fade, 0); }
  }
  if (b->banner[0] && img_loaded(b->banner) && !b->fade.on && b->fade.v < 1) tween_to(&b->fade, 1, 0.5f, EASE_OUT);
}

/* ---- drawing ---- */
static void draw_filters(Br *b, float *menuX, float *menuW) {
  float x = LEFT, ty = FILT_Y + (FILT_H - text_line_height(24)) / 2.0f, fx[F_N + 1], fw[F_N + 1], lw[F_N];
  const char *val[F_N]; int n = nfilters(b), on = !tabs_on() && !b->grid;
  if (b->fcol >= n) b->fcol = n - 1;
  for (int f = 0; f < F_N; f++) {
    Opt o[MENU_N]; int on_ = options(b, f, o); val[f] = o[chosen(b, f, o, on_)].lb;
    lw[f] = text_width(filter_name(f), 24, 500, 0) + 12;
    fw[f] = 26 + lw[f] + text_width(val[f], 24, 700, 0) + 14 + 18 + 22; x += fw[f] + FILT_GAP;
  }
  if (n > F_N) { fw[F_RESET] = 26 + 24 + 10 + text_width(tr("Reset"), 24, 700, 0) + 26; x += fw[F_RESET] + FILT_GAP; }
  for (int f = 0; f < F_N && x - FILT_GAP > SB_W - LEFT; f++) if (b->sel[f][0]) { x -= lw[f]; fw[f] -= lw[f]; lw[f] = 0; } /* too long: what is chosen says enough without its name */
  x = LEFT;
  for (int f = 0; f < n; f++) { fx[f] = x; x += fw[f] + FILT_GAP; }
  for (int f = 0; f < n; f++) {
    ui_glass(fx[f], FILT_Y, fw[f], FILT_H, FILT_H / 2, 1, f + 1);
    if (f < F_SORT && b->sel[f][0]) gfx_ring(fx[f], FILT_Y, fw[f], FILT_H, FILT_H / 2, 2, col_alpha(ACC2 | 0xff000000u, 0.9f)); /* (it narrows the list) */
    hit_add(fx[f], FILT_Y, fw[f], FILT_H, ptr_filter, f, 0);
  }
  float nx = b->menu < 0 && on ? nudge_x(&b->nudge) : 0, ny = b->menu < 0 && on ? nudge_y(&b->nudge) : 0;
  if (on) {
    if (b->pill.v < 0.01f) { tween_set(&b->glide, fx[b->fcol]); tween_set(&b->glideW, fw[b->fcol]); b->lastX = fx[b->fcol]; }
    else { tween_to(&b->glide, fx[b->fcol], GLIDE_DUR, GLIDE_EASE); tween_to(&b->glideW, fw[b->fcol], GLIDE_DUR, GLIDE_EASE); }
  }
  tween_to(&b->pill, (float)on, 0.2f, EASE_CSS_EASE);
  if (b->pill.v > 0.001f) {
    float sw = b->glideW.v * (1 + 0.1f * b->stretch), sh = FILT_H * (1 - 0.08f * b->stretch);
    lglass_accent(b->glide.v + (b->glideW.v - sw) / 2 + nx, FILT_Y + (FILT_H - sh) / 2 + ny, sw, sh, sh / 2, b->pill.v);
  }
  for (int f = 0; f < n; f++) {
    int foc = on && f == b->fcol; float tx = fx[f] + 26 + (foc ? nx : 0), y = ty + (foc ? ny : 0);
    if (f == F_RESET) { icon_draw("close", tx, FILT_Y + (FILT_H - 24) / 2 + (foc ? ny : 0), 24, WHITE_A(foc ? 255 : 220)); text_draw(tr("Reset"), tx + 34, y, 24, 700, WHITE_A(foc ? 255 : 230), 0, 0, ALIGN_LEFT); continue; }
    if (lw[f] > 0) text_draw(filter_name(f), tx, y, 24, 500, WHITE_A(foc ? 215 : 150), 0, 0, ALIGN_LEFT);
    text_draw(val[f], tx + lw[f], y, 24, 700, WHITE_A(foc ? 255 : 235), 0, 0, ALIGN_LEFT);
    ui_chevron(fx[f] + fw[f] - 22 - 9 + (foc ? nx : 0), FILT_Y + FILT_H / 2 + (foc ? ny : 0), f == b->menu ? b->m.in.v : 0, WHITE_A(foc ? 255 : 170));
  }
  if (b->total >= 0 && !b->fresh) {
    char c[64]; snprintf(c, sizeof c, b->type[0] == 'm' ? tr("%d films") : tr("%d series"), b->total);
    if (x + 20 + text_width(c, 24, 500, 0) < SB_W - LEFT) text_draw(c, SB_W - LEFT, ty, 24, 600, WHITE_A(215), 0, 0, ALIGN_RIGHT);
  }
  if (b->menu >= 0) { *menuX = fx[b->menu]; *menuW = fw[b->menu]; }
}
static void draw_menu(Br *b, float x, float w) {
  Opt o[MENU_N]; const char *lb[MENU_N]; int n = options(b, b->menu, o);
  for (int i = 0; i < n; i++) lb[i] = o[i].lb;
  ui_menu_draw(&b->m, lb, n, chosen(b, b->menu, o, n), x, 0, FILT_Y + FILT_H + 12, w, nudge_y(&b->nudge), ptr_opt, ptr_close);
}
static void draw_grid(Br *b) {
  gfx_clip_push(0, CLIP_Y, SB_W, SB_H - CLIP_Y); gfx_opacity_push(b->dim.v);
  int r0 = (int)b->y.v - 1; if (r0 < 0) r0 = 0;
  for (int i = r0 * COLS; i < b->n; i++) {
    float y = GRID_Y + (i / COLS - b->y.v) * STEP;
    if (y > SB_H) break;
    float x = LEFT + (i % COLS) * (PW + GAP), a = y < GRID_Y - 1 ? 1 - (GRID_Y - y) / STEP * 2.2f : 1;
    if (a <= 0) continue;
    const CvTitle *t = &b->items[i];
    int f = b->grid && !tabs_on() && i == b->idx;
    float nx = f ? nudge_x(&b->nudge) : 0, ny = f ? nudge_y(&b->nudge) : 0;
    ui_card(t->poster, x + nx, y + ny, PW, PH, 14, f, a);
    ui_access_badge(t->access, t->bought, x + nx + 10, y + ny + 10, 30, a);
    if (a > 0.6f && !b->fresh) hit_add(x, y, PW, PH, ptr_card, i, 0);
  }
  gfx_opacity_pop(); gfx_clip_pop();
}
static void draw(void) {
  Br *b = page();
  float mx = 0, mw = 0;
  ui_backdrop(b->banner, b->fade.v);
  tabs_draw();
  tabs_page_push();
  if (b->n && b->idx < b->n) { gfx_opacity_push(b->dim.v); ui_hero(&b->items[b->idx], LEFT, HERO_Y, 52, 2, 1); gfx_opacity_pop(); }
  draw_grid(b);
  float cy = GRID_Y + (SB_H - GRID_Y) / 2 - 40;
  if (b->fresh && b->failed) {
    text_draw(tr("cavea.plus did not answer"), SB_W / 2, cy - 70, 40, 700, WHITE_A(255), 0, 1400, ALIGN_CENTER);
    const char *l = tr("Try again"); float w = ui_button_w(l, "restart");
    ui_button(l, "restart", SB_W / 2 - w / 2, cy, 68, b->grid && !tabs_on() ? 1 : 0);
    hit_add(SB_W / 2 - w / 2, cy, w, 68, ptr_retry, 0, 0);
  } else if (b->fresh) ui_spinner(SB_W / 2, cy, 34, 1);
  else if (!b->n && b->done) text_draw(tr("Nothing found"), SB_W / 2, cy, 36, 600, WHITE_A(200), 0, 1400, ALIGN_CENTER);
  draw_filters(b, &mx, &mw);
  if (b->menu >= 0) draw_menu(b, mx, mw);
  tabs_page_pop();
  tabs_draw_over();
}

static Screen Films = { .enter = enter, .key = key, .tick = tick, .draw = draw }, Series = { .enter = enter, .key = key, .tick = tick, .draw = draw };
Screen *films_screen(void) { return &Films; }
Screen *series_screen(void) { return &Series; }
