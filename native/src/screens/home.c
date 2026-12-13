/* SPDX-License-Identifier: GPL-3.0-only */
/* Home: the focused title large at the top (its banner behind the page), Cavea's rows of posters below.
   Up from the first row reaches the top bar. Signed in, the profile's Continue Watching comes first,
   asked again each time home shows (OK on it plays the episode it names). */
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
#include "ui/img.h"
#include "ui/text.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROWS_Y 552.0f
#define CARD_Y 60.0f /* the posters, below their row's title */
#define GAP 28.0f
#define LEFT 100.0f
static float PW = 250, PH = 370; /* a poster, as large as Home Studio says */
#define ROW_H (PH + 108) /* the next row: its title only, at the screen's foot (below it with large posters) */
static void measure(void) { const char *z = store_get("posterSize", "medium"); PW = !strcmp(z, "small") ? 200 : !strcmp(z, "large") ? 300 : 250; PH = PW * 1.48f; }

static struct {
  CvHome *home;
  int loading, failed, row, col;
  int *cols;   /* the column each row was left at */
  Tween y, *x; /* the rows' vertical scroll (in rows), each row's horizontal scroll (in columns) */
  Tween fade;  /* the banner, faded in after each change of title */
  char banner[256];
  Nudge nudge;
  UiEdge edge; int edgeRow; /* the row the pointer scrolls at its edge, -1 none */
  char lang[8]; int signedIn; /* the content language the rows came in, and whether signed in */
  CvRow *cont;   /* Continue Watching, waiting for the rows when it comes first */
  unsigned contGen, prof, turn; /* (prof: the profile Continue Watching was asked for; turn: counts the changes of the rows) */
} H = { .edgeRow = -1 };

static void edge_done(void);
static const CvTitle *focused(void) {
  if (!H.home || H.row >= H.home->n) return NULL;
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
  CvHome *h = H.home; H.turn++;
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
static void load(void);
static void load_cont(void);
static void home_done(CvHome *h, void *ud) {
  H.loading = 0;
  if (strcmp(H.lang, store_get("contentLang", "en")) || H.signedIn != cavea_signed_in()) { cavea_home_free(h); load(); load_cont(); return; } /* (changed meanwhile) */
  if (!h || !h->n) { H.failed = 1; cavea_home_free(h); return; }
  H.home = h; H.turn++;
  H.cols = calloc(h->n, sizeof *H.cols);
  H.x = calloc(h->n, sizeof *H.x);
  for (int i = 0; i < h->n; i++) tween_set(&H.x[i], 0);
  if (H.cont) { put_cont(H.cont); H.cont = NULL; }
}
static void load_cont(void) {
  int other = H.prof != cavea_profile_serial(); H.contGen++; H.prof = cavea_profile_serial();
  if (other || !cavea_signed_in()) { if (H.home) put_cont(NULL); cavea_row_free(H.cont); H.cont = NULL; } /* (never another profile's) */
  if (cavea_signed_in()) cavea_continue(cont_done, (void *)(uintptr_t)H.contGen);
}
static void load(void) {
  H.loading = 1; H.failed = 0;
  snprintf(H.lang, sizeof H.lang, "%s", store_get("contentLang", "en")); H.signedIn = cavea_signed_in();
  cavea_home(home_done, NULL);
}
static int fresh(void) { /* another language, signed in or out (the badges): the rows again; 1 asked for */
  if (H.home && (strcmp(H.lang, store_get("contentLang", "en")) || H.signedIn != cavea_signed_in())) {
    H.edgeRow = -1; cavea_home_free(H.home); H.home = NULL; free(H.cols); H.cols = NULL; free(H.x); H.x = NULL;
    H.row = H.col = 0; H.banner[0] = 0; H.turn++; H.failed = 0;
  }
  if (H.home || H.loading) return 0;
  tween_set(&H.y, 0); tween_set(&H.fade, 0); load(); return 1;
}
static void enter(const void *params) {
  (void)params; fresh();
  float was = PW; measure();
  if (H.home && PW != was) for (int i = 0; i < H.home->n; i++) { /* more or fewer of them fit now: the row full, its focus in view */
    int fit = fit_cols(), c = i == H.row ? H.col : H.cols[i];
    tween_set(&H.x[i], fmaxf(0, fmaxf((float)(c - fit + 1), fminf(H.x[i].to, (float)(H.home->rows[i].n - fit)))));
  }
  load_cont();
}

static void open_title(const CvTitle *t) { app_go(SCR_TITLE, t); }

/* the pointer: pointing focuses, a click is OK */
static void ptr_card(int row, int col) {
  if (!H.home || row >= H.home->n || col >= H.home->rows[row].n) return;
  if (row != H.row) H.cols[H.row] = H.col;
  tabs_off(); H.row = row; H.col = col; /* (nothing scrolls under the hand: the next key brings the rows to it) */
}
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
  if (tabs_on()) return tabs_key(k);
  if (!H.home) {
    if (k == K_OK && H.failed) { cavea_need_user(); load(); load_cont(); }
    if (k == K_UP) { tabs_focus(); return 1; }
    return 0;
  }
  CvRow *r = &H.home->rows[H.row];
  switch (k) {
  case K_LEFT: if (H.col > 0) H.col--; else nudge_start(&H.nudge, k); break;
  case K_RIGHT: if (H.col < r->n - 1) H.col++; else nudge_start(&H.nudge, k); break;
  case K_UP:
    if (H.row == 0) { tabs_focus(); return 1; }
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
  tween_tick(&H.y, dt); tween_tick(&H.fade, dt); nudge_tick(&H.nudge, dt); tabs_tick(dt);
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

static void time_left(const CvTitle *t, float x, float y, float a) { /* over its bar */
  float s = t->progress > 0.001f ? t->at / t->progress - t->at : 0; char l[48], b[64]; int m = (int)(s / 60 + 0.5f);
  if (m < 1) return;
  cavea_fmt_length(l, sizeof l, m); snprintf(b, sizeof b, tr("%s left"), l);
  int px = 18; while (px > 13 && text_width(b, px, 700, 0) > PW - 52) px--;
  float w = text_width(b, px, 700, 0) + 24;
  gfx_rrect(x + 14, y + PH - 64, w, 34, 17, BLACK_A((int)(165 * a)));
  text_draw(b, x + 26, y + PH - 47 - text_line_height(px) / 2.0f, px, 700, WHITE_A((int)(240 * a)), 0, PW - 52, ALIGN_LEFT);
}
static int still; /* drawn as a picture of itself: its first title focused, whatever has the focus */
static void draw_page(const CvTitle *t) {
  if (!H.home) {
    if (H.loading) ui_spinner(SB_W / 2, SB_H / 2, 34, 1);
    else if (H.failed) {
      text_draw(tr("cavea.plus did not answer"), SB_W / 2, SB_H / 2 - 40, 40, 700, WHITE_A(255), 0, 1400, ALIGN_CENTER);
      float tw = ui_button_w(tr("Try again"), "restart");
      ui_button(tr("Try again"), "restart", SB_W / 2 - tw / 2, SB_H / 2 + 30, 68, 1);
      hit_add(SB_W / 2 - tw / 2, SB_H / 2 + 30, tw, 68, ptr_none, 0, 0);
    }
    return;
  }
  if (t) ui_hero(t, LEFT, 176, 64, 3, 0);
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
      int f = (still || !tabs_on()) && i == H.row && c == H.col;
      float nx = f ? nudge_x(&H.nudge) : 0, ny = f ? nudge_y(&H.nudge) : 0;
      ui_card(r->items[c].poster, x + nx, ry + CARD_Y + ny, PW, PH, 14, f, a);
      if (!r->items[c].card) ui_access_badge(r->items[c].access, r->items[c].bought, x + nx + 10, ry + CARD_Y + 10 + ny, 30, a);
      if (r->cont && r->items[c].progress > 0) {
        ui_progress(x + nx, ry + CARD_Y + ny, PW, PH, r->items[c].progress);
        if (strcmp(store_get("contLeft", "true"), "false")) time_left(&r->items[c], x + nx, ry + CARD_Y + ny, a);
      }
      if (a > 0.6f) hit_add(x, ry + CARD_Y, PW, PH, ptr_card, i, c);
    }
  }
  gfx_clip_pop();
}
static void draw(void) {
  const CvTitle *t = focused();
  if (t) ui_backdrop(H.banner, H.fade.v);
  tabs_draw();
  tabs_page_push();
  draw_page(t);
  tabs_page_pop();
  tabs_draw_over();
}

unsigned home_rows(int again) {
  if (((again || !H.failed) && fresh()) || H.prof != cavea_profile_serial()) load_cont();
  return H.turn;
}
const CvTitle *home_first(void) {
  for (int r = 0; H.home && r < H.home->n; r++) for (int k = 0; k < H.home->rows[r].n; k++) if (H.home->rows[r].items[k].banner[0]) return &H.home->rows[r].items[k];
  return NULL;
}
int home_still(void) {
  if (!H.home) return 0;
  int row = H.row, col = H.col; int two = H.home->n > 1; Tween y = H.y, x = H.x[0], x1 = H.x[two]; float w = PW, h = PH; Nudge n = H.nudge;
  H.row = H.col = 0; tween_set(&H.y, 0); tween_set(&H.x[0], 0); tween_set(&H.x[two], 0); H.nudge = (Nudge){ 0 }; measure(); still = 1;
  const CvTitle *t = focused();
  ui_backdrop(t->banner, 1); tabs_draw_bare(); draw_page(t); ui_backdrop_forget();
  still = 0; H.row = row; H.col = col; H.y = y; H.x[two] = x1; H.x[0] = x; H.nudge = n; PW = w; PH = h;
  return 1;
}

static Screen S = { .enter = enter, .key = key, .tick = tick, .draw = draw };
Screen *home_screen(void) { return &S; }
