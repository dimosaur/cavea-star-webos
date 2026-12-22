/* SPDX-License-Identifier: GPL-3.0-only */
/* Watchlist: what the profile saved to watch, here or on the website, the focused title at the top as on Films. Asked for
   again each time the page shows; what is there stays until the answer. A title's own page puts it on the list or takes
   it off; an empty list has no page (tabs.c). */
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
#define GRID_Y 452.0f
#define CLIP_Y (GRID_Y - 18) /* (the focused poster grows past its place) */
#define REST 0.2f /* a title passed over: its banner is not asked for */
#define RETRY 4 /* no answer: asked again by itself */

static struct {
  CvTitle *items; int n, idx, failed;
  unsigned gen, who /* the profile it is of */; char lang[8]; double askAt /* 0 nothing to ask */;
  Tween y, fade; char banner[256]; double restAt; int restIdx;
  Nudge nudge;
} L;

static void scroll(void) { tween_to(&L.y, (float)(L.idx / COLS), 0.4f, EASE_ROW); }
static void came(CvTitle *items, int n, void *ud) {
  if ((unsigned)(uintptr_t)ud != L.gen) { free(items); return; }
  L.failed = !items;
  if (!items) { L.askAt = app_now() + RETRY; return; }
  int to = L.idx < n ? L.idx : n ? n - 1 : 0; /* the focus stays on its title, or on the place it had */
  for (int i = 0; L.idx < L.n && i < n; i++) if (!strcmp(items[i].id, L.items[L.idx].id)) to = i;
  free(L.items); L.items = items; L.n = n; L.idx = to; L.restIdx = -1; scroll();
}
static void ask(void) {
  L.askAt = 0; L.gen++;
  if (!cavea_signed_in()) return;
  cavea_need_user();
  cavea_watchlist(came, (void *)(uintptr_t)L.gen);
}
static void enter(const void *params) {
  (void)params;
  const char *l = store_get("contentLang", "en");
  if (strcmp(L.lang, l) || L.who != cavea_profile_serial()) { /* another language, another profile's */
    snprintf(L.lang, sizeof L.lang, "%s", l); L.who = cavea_profile_serial();
    free(L.items); L.items = NULL; L.n = L.idx = L.failed = 0; L.banner[0] = 0; L.restIdx = -1;
    tween_set(&L.y, 0); tween_set(&L.fade, 0);
  }
  ask();
}

static int key(int k) {
  if (tabs_on()) return tabs_key(k);
  int row = L.idx / COLS, col = L.idx % COLS;
  switch (k) {
  case K_LEFT: if (col > 0) L.idx--; else nudge_start(&L.nudge, k); break;
  case K_RIGHT: if (col < COLS - 1 && L.idx < L.n - 1) L.idx++; else nudge_start(&L.nudge, k); break;
  case K_UP: if (!row) { tabs_focus(); return 1; } L.idx -= COLS; break;
  case K_DOWN:
    if (!L.n || row == (L.n - 1) / COLS) { nudge_start(&L.nudge, k); break; }
    L.idx = L.idx + COLS < L.n ? L.idx + COLS : L.n - 1; break;
  case K_OK: if (L.idx < L.n) app_go(SCR_TITLE, &L.items[L.idx]); return 1;
  case K_BACK: if (!L.idx) return 0; L.idx = 0; break;
  default: return 0;
  }
  scroll();
  return 1;
}
static void ptr_card(int i, int u) { (void)u; if (i < L.n) { tabs_off(); L.idx = i; } }

static void tick(float dt) {
  tabs_tick(dt);
  if (app_screen() != SCR_WATCHLIST) return; /* (another page opened) */
  if (L.who != cavea_profile_serial()) enter(NULL);
  if (!L.n && !tabs_on()) tabs_focus(); /* (nothing here to focus) */
  if (L.askAt > 0 && app_now() >= L.askAt) ask();
  tween_tick(&L.y, dt); tween_tick(&L.fade, dt); nudge_tick(&L.nudge, dt);
  if (L.idx < L.n) {
    if (L.restIdx != L.idx) { L.restAt = L.restIdx < 0 ? 0 : app_now() + REST; L.restIdx = L.idx; }
    const char *u = L.items[L.idx].banner;
    if (strcmp(u, L.banner) && app_now() >= L.restAt) { snprintf(L.banner, sizeof L.banner, "%s", u); tween_set(&L.fade, 0); }
  } else L.banner[0] = 0;
  if (L.banner[0] && img_loaded(L.banner) && !L.fade.on && L.fade.v < 1) tween_to(&L.fade, 1, 0.5f, EASE_OUT);
}

static void draw_grid(void) {
  gfx_clip_push(0, CLIP_Y, SB_W, SB_H - CLIP_Y);
  for (int i = 0; i < L.n; i++) {
    float x = LEFT + (i % COLS) * (PW + GAP), y = GRID_Y + (i / COLS - L.y.v) * STEP;
    if (y > SB_H) break;
    float a = y < GRID_Y - 1 ? 1 - (GRID_Y - y) / STEP * 2.2f : 1;
    if (a <= 0) continue;
    const CvTitle *t = &L.items[i]; int f = !tabs_on() && i == L.idx;
    float nx = f ? nudge_x(&L.nudge) : 0, ny = f ? nudge_y(&L.nudge) : 0;
    ui_card(t->poster, x + nx, y + ny, PW, PH, 14, f, a);
    ui_access_badge(t->access, t->bought, x + nx + 10, y + ny + 10, 30, a);
    if (a > 0.6f) hit_add(x, y, PW, PH, ptr_card, i, 0);
  }
  gfx_clip_pop();
}
static void draw(void) {
  if (L.banner[0]) ui_backdrop(L.banner, L.fade.v); else ui_glows(1);
  tabs_draw();
  tabs_page_push();
  if (L.n) { ui_hero(&L.items[L.idx], LEFT, HERO_Y, 52, 2, 1); draw_grid(); }
  else if (L.failed) text_draw(tr("cavea.plus did not answer"), SB_W / 2, SB_H / 2 - 30, 40, 700, WHITE_A(255), 0, 1400, ALIGN_CENTER);
  else ui_spinner(SB_W / 2, SB_H / 2, 34, 1);
  tabs_page_pop();
  tabs_draw_over();
}

static Screen S = { .enter = enter, .key = key, .tick = tick, .draw = draw };
Screen *watchlist_screen(void) { return &S; }
