/* SPDX-License-Identifier: GPL-3.0-only */
/* Home: the focused title large at the top (its banner behind the page), Cavea's rows of posters below.
   Up from the first row reaches the account button. Signed in, the profile's Continue Watching comes first,
   asked again each time home shows (OK on it plays the episode it names). */
#include "screens/screens.h"
#include "screens/common.h"
#include "core/app.h"
#include "core/cavea.h"
#include "core/hit.h"
#include "core/keys.h"
#include "core/store.h"
#include "core/tr.h"
#include "ui/gfx.h"
#include "ui/img.h"
#include "ui/text.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROWS_Y 552.0f
#define ROW_H 478.0f /* the next row: its title only, at the screen's foot */
#define CARD_Y 60.0f /* the posters, below their row's title */
#define PW 250.0f
#define PH 370.0f
#define GAP 28.0f
#define LEFT 100.0f

static struct {
  CvHome *home;
  int loading, failed, row, col, top;
  int *cols;   /* the column each row was left at */
  Tween y, *x; /* the rows' vertical scroll (in rows), each row's horizontal scroll (in columns) */
  Tween fade;  /* the banner, faded in after each change of title */
  char banner[256];
  Nudge nudge;
  UiEdge edge; int edgeRow; /* the row the pointer scrolls at its edge, -1 none */
  char lang[8]; int signedIn; /* the content language the rows came in, and whether signed in */
  CvRow *cont;   /* Continue Watching, waiting for the rows when it comes first */
  unsigned contGen, prof; /* (prof: the profile Continue Watching was asked for) */
} H = { .edgeRow = -1 };

static void edge_done(void);
static const CvTitle *focused(void) {
  if (!H.home || H.top || H.row >= H.home->n) return NULL;
  return &H.home->rows[H.row].items[H.col];
}
static int fit_cols(void) { return (int)((SB_W - LEFT) / (PW + GAP)); } /* whole posters in view */
static void scroll_to(int row, int col) {
  CvRow *r = &H.home->rows[row];
  int fit = fit_cols(), first = col - fit + 1;
  if (first < 0) first = 0;
  if (first > r->n - fit) first = r->n - fit > 0 ? r->n - fit : 0;
  tween_to(&H.x[row], (float)first, 0.35f, EASE_ROW);
  tween_to(&H.y, (float)row, 0.4f, EASE_ROW);
}
/* Continue Watching into row 0 (or out of it): the focus stays on what it was on */
static void put_cont(CvRow *c) {
  CvHome *h = H.home;
  edge_done(); /* (the rows are about to move) */
  int had = h->n && h->rows[0].cont, has = c && c->n;
  if (had) free(h->rows[0].items);
  if (had && has) {
    h->rows[0] = *c;
    if (H.cols[0] >= c->n) H.cols[0] = c->n - 1;
    if (H.row == 0 && H.col >= c->n) H.col = c->n - 1;
    if (H.x[0].v > H.cols[0]) tween_set(&H.x[0], (float)H.cols[0]);
  } else if (had) {
    memmove(h->rows, h->rows + 1, sizeof *h->rows * --h->n);
    memmove(H.cols, H.cols + 1, sizeof *H.cols * h->n); memmove(H.x, H.x + 1, sizeof *H.x * h->n);
    if (H.row > 0) H.row--; else H.col = H.cols[0];
    tween_set(&H.y, (float)H.row);
  } else if (has) {
    h->rows = realloc(h->rows, sizeof *h->rows * (h->n + 1));
    H.cols = realloc(H.cols, sizeof *H.cols * (h->n + 1)); H.x = realloc(H.x, sizeof *H.x * (h->n + 1));
    memmove(h->rows + 1, h->rows, sizeof *h->rows * h->n); h->rows[0] = *c;
    memmove(H.cols + 1, H.cols, sizeof *H.cols * h->n); memmove(H.x + 1, H.x, sizeof *H.x * h->n);
    h->n++; H.cols[0] = 0; tween_set(&H.x[0], 0);
    if (H.row || H.col) { H.row++; tween_set(&H.y, (float)H.row); } /* (at the very start: Continue Watching focused) */
  }
  if (c) { if (has) c->items = NULL; cavea_row_free(c); }
}
static void cont_done(CvRow *c, void *ud) {
  if ((unsigned)(uintptr_t)ud != H.contGen) { cavea_row_free(c); return; }
  if (!c) return; /* (a failure keeps the row shown) */
  if (H.home) put_cont(c); else { cavea_row_free(H.cont); H.cont = c; }
}
static void home_done(CvHome *h, void *ud) {
  H.loading = 0;
  if (!h || !h->n) { H.failed = 1; cavea_home_free(h); return; }
  H.home = h;
  H.cols = calloc(h->n, sizeof *H.cols);
  H.x = calloc(h->n, sizeof *H.x);
  for (int i = 0; i < h->n; i++) tween_set(&H.x[i], 0);
  if (H.cont) { put_cont(H.cont); H.cont = NULL; }
}
static void load_cont(void) {
  H.contGen++; H.prof = cavea_profile_serial();
  if (cavea_signed_in()) cavea_continue(cont_done, (void *)(uintptr_t)H.contGen);
  else if (H.home) put_cont(NULL);
  else { cavea_row_free(H.cont); H.cont = NULL; }
}
static void load(void) {
  H.loading = 1; H.failed = 0;
  snprintf(H.lang, sizeof H.lang, "%s", store_get("contentLang", "en")); H.signedIn = cavea_signed_in();
  cavea_home(home_done, NULL);
}
static void enter(const void *params) {
  (void)params;
  if (H.home && (strcmp(H.lang, store_get("contentLang", "en")) || H.signedIn != cavea_signed_in())) { /* another language, signed in or out (the badges): the rows again */
    H.edgeRow = -1; cavea_home_free(H.home); H.home = NULL; free(H.cols); H.cols = NULL; free(H.x); H.x = NULL;
    H.row = H.col = 0; H.banner[0] = 0;
  }
  if (!H.home && !H.loading) { tween_set(&H.y, 0); tween_set(&H.fade, 0); load(); }
  load_cont();
}

static void open_title(const CvTitle *t) { app_go(SCR_TITLE, t); }
static void account(void) { app_go(SCR_SETTINGS, NULL); }

/* the pointer: pointing focuses, a click is OK */
static void ptr_card(int row, int col) {
  if (!H.home || row >= H.home->n || col >= H.home->rows[row].n) return;
  if (row != H.row) H.cols[H.row] = H.col;
  H.top = 0; H.row = row; H.col = col; /* (nothing scrolls under the hand: the next key brings the rows to it) */
}
static void ptr_account(int a, int b) { (void)a; (void)b; if (!H.top) H.cols[H.row] = H.col; H.top = 1; }
static void ptr_none(int a, int b) { (void)a; (void)b; }
/* a row scrolled at its edge: it stops on a whole poster, the focus of that row kept in view */
static void edge_done(void) {
  int row = H.edgeRow; H.edgeRow = -1;
  if (row < 0 || !H.home || row >= H.home->n) return;
  int n = H.home->rows[row].n, first = (int)(H.x[row].v + 0.5f), last = first + fit_cols() - 1;
  tween_to(&H.x[row], (float)first, 0.2f, EASE_OUT);
  int *c = row == H.row ? &H.col : &H.cols[row];
  if (last > n - 1) last = n - 1;
  if (*c < first) *c = first;
  if (*c > last) *c = last;
}
static void edge_tick(float dt) {
  int row = -1;
  if (H.home && app_pointer_on()) {
    float px, py; app_pointer_at(&px, &py);
    for (int i = 0; i < H.home->n && row < 0; i++) { float y = ROWS_Y + (i - H.y.v) * ROW_H + CARD_Y; if (y > ROWS_Y - 70 && py >= y && py < y + PH) row = i; }
  }
  if (H.edgeRow >= 0 && row != H.edgeRow) edge_done();
  if (row < 0) { ui_edge_scroll(&H.edge, -1, 0, 0, dt); return; }
  float step = PW + GAP, max = (H.home->rows[row].n - fit_cols()) * step, pos = ui_edge_scroll(&H.edge, row, H.x[row].v * step, max, dt);
  if (H.edge.going) { tween_set(&H.x[row], pos / step); H.edgeRow = row; } else if (H.edgeRow >= 0) edge_done();
}

static int key(int k) {
  edge_done();
  if (!H.home) {
    if (k == K_OK && H.failed) load();
    return 0;
  }
  if (H.top) {
    if (k == K_DOWN) { H.top = 0; return 1; }
    if (k == K_OK) { account(); return 1; }
    if (k == K_LEFT || k == K_RIGHT || k == K_UP) nudge_start(&H.nudge, k);
    return k != K_BACK;
  }
  CvRow *r = &H.home->rows[H.row];
  switch (k) {
  case K_LEFT: if (H.col > 0) H.col--; else nudge_start(&H.nudge, k); break;
  case K_RIGHT: if (H.col < r->n - 1) H.col++; else nudge_start(&H.nudge, k); break;
  case K_UP:
    if (H.row == 0) { H.top = 1; return 1; }
    H.cols[H.row] = H.col; H.row--; H.col = H.cols[H.row]; break;
  case K_DOWN:
    if (H.row == H.home->n - 1) { nudge_start(&H.nudge, k); return 1; }
    H.cols[H.row] = H.col; H.row++; H.col = H.cols[H.row]; break;
  case K_OK: open_title(&r->items[H.col]); return 1;
  case K_BACK:
    if (H.row || H.col) { H.row = H.col = 0; scroll_to(0, 0); for (int i = 0; i < H.home->n; i++) H.cols[i] = 0; return 1; }
    return 0;
  default: return 0;
  }
  scroll_to(H.row, H.col);
  return 1;
}

static void tick(float dt) {
  tween_tick(&H.y, dt); tween_tick(&H.fade, dt); nudge_tick(&H.nudge, dt);
  if (H.prof != cavea_profile_serial() && app_screen() == SCR_HOME) load_cont(); /* a profile chosen (at start, or in Settings) */
  if (H.home) for (int i = 0; i < H.home->n; i++) tween_tick(&H.x[i], dt);
  edge_tick(dt);
  const CvTitle *t = focused();
  if (t && strcmp(t->banner, H.banner)) {
    snprintf(H.banner, sizeof H.banner, "%s", t->banner);
    tween_set(&H.fade, 0);
  }
  if (H.banner[0] && img_loaded(H.banner) && !H.fade.on && H.fade.v < 1) tween_to(&H.fade, 1, 0.5f, EASE_OUT);
}

static void draw_hero(const CvTitle *t) {
  ui_backdrop(H.banner, H.fade.v);
  if (!t) return;
  float y = 176;
  float lw = 0;
  if (t->label[0]) {
    lw = text_width(t->label, 22, 700, 1) + 28;
    gfx_rrect(LEFT, y, lw, 38, 19, ACC | 0xff000000u);
    text_draw(t->label, LEFT + 14, y + 7, 22, 700, WHITE_A(255), 1, lw, ALIGN_LEFT);
    lw += 12;
  }
  if (ui_access_badge(t->access, t->bought, LEFT + lw, y, 38, 1) || lw) y += 56;
  ui_name(t->name, LEFT, y, 64);
  char meta[96]; int n = 0;
  if (t->year) n += snprintf(meta + n, sizeof meta - n, "%d", t->year);
  if (t->type[0]) snprintf(meta + n, sizeof meta - n, "%s%s", n ? "  ·  " : "", !strcmp(t->type, "series") ? tr("Series") : !strcmp(t->type, "movie") ? tr("Film") : t->type);
  text_draw(meta, LEFT, y + 86, 28, 500, WHITE_A(190), 0, 900, ALIGN_LEFT);
  text_draw_wrapped(t->desc, LEFT, y + 136, 900, 3, 26, 400, WHITE_A(170), 0, ALIGN_LEFT, 36);
}

static void draw(void) {
  if (!H.home) {
    ui_logo(LEFT, 60, 52);
    if (H.loading) ui_spinner(SB_W / 2, SB_H / 2, 34, 1);
    else if (H.failed) {
      text_draw(tr("cavea.plus did not answer"), SB_W / 2, SB_H / 2 - 40, 40, 700, WHITE_A(255), 0, 1400, ALIGN_CENTER);
      float tw = ui_button_w(tr("Try again"), "restart");
      ui_button(tr("Try again"), "restart", SB_W / 2 - tw / 2, SB_H / 2 + 30, 68, 1);
      hit_add(SB_W / 2 - tw / 2, SB_H / 2 + 30, tw, 68, ptr_none, 0, 0);
    }
    return;
  }
  draw_hero(focused());
  ui_logo(LEFT, 60, 52);
  const char *acc = cavea_signed_in() ? (cavea_user_name()[0] ? cavea_user_name() : tr("Settings")) : tr("Settings");
  float bw = ui_button_w(acc, NULL);
  ui_button(acc, NULL, SB_W - LEFT - bw + (H.top ? nudge_x(&H.nudge) : 0), 56, 64, H.top ? 1 : 0);
  hit_add(SB_W - LEFT - bw, 56, bw, 64, ptr_account, 0, 0);

  gfx_clip_push(0, ROWS_Y - 70, SB_W, SB_H - ROWS_Y + 70);
  for (int i = 0; i < H.home->n; i++) {
    float ry = ROWS_Y + (i - H.y.v) * ROW_H;
    if (ry > SB_H || ry + ROW_H < ROWS_Y - 70) continue;
    float a = ry < ROWS_Y - 1 ? 1 - (ROWS_Y - ry) / ROW_H * 2.2f : 1;
    if (a <= 0) continue;
    CvRow *r = &H.home->rows[i];
    text_draw(r->title, LEFT, ry, 30, 700, WHITE_A((int)(235 * a)), 0, 1400, ALIGN_LEFT);
    for (int c = 0; c < r->n; c++) {
      float x = LEFT + (c - H.x[i].v) * (PW + GAP);
      if (x > SB_W || x + PW < 0) continue;
      int f = !H.top && i == H.row && c == H.col;
      float nx = f ? nudge_x(&H.nudge) : 0, ny = f ? nudge_y(&H.nudge) : 0;
      ui_card(r->items[c].poster, x + nx, ry + CARD_Y + ny, PW, PH, 14, f, a);
      ui_access_badge(r->items[c].access, r->items[c].bought, x + nx + 10, ry + CARD_Y + 10 + ny, 30, a);
      if (r->cont && r->items[c].progress > 0) ui_progress(x + nx, ry + CARD_Y + ny, PW, PH, r->items[c].progress);
      if (a > 0.6f) hit_add(x, ry + CARD_Y, PW, PH, ptr_card, i, c);
    }
  }
  gfx_clip_pop();
}

static Screen S = { .enter = enter, .key = key, .tick = tick, .draw = draw };
Screen *home_screen(void) { return &S; }
