/* SPDX-License-Identifier: GPL-3.0-only */
/* Search, laid out as StremioOrigin's: the app's own keyboard at the left (Georgian and English letters, so nothing
   hangs on which keyboards the TV has, and nothing covers what is found), the titles found at the right, as it is typed.
   cavea.plus searches, for an account signed in. */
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
#include "ui/kb.h"
#include "ui/text.h"
#include <SDL2/SDL.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LEFT 100.0f
#define TOP 166.0f
#define GX 720.0f
#define COLS 4
#define PW 245.0f
#define PH 363.0f
#define GAP 40.0f
#define GRID_Y (TOP + 58)
#define ROW_H 433.0f
#define WAIT 0.3f /* typed on meanwhile: not asked for yet */
#define RETRY 4 /* no answer: asked again by itself */

static struct {
  char q[128], asked[128], shown[128]; /* typed; asked for; what the titles shown answer */
  CvTitle *items; int n;
  int zone /* 0 the keyboard, 1 the titles, 2 Sign in */, idx; Kb kb;
  int loading, failed; unsigned gen; double askAt /* 0 nothing to ask */;
  char lang[8]; int signedIn; unsigned who;
  Tween y, in, dim;
  Nudge nudge;
} S;

static void found(CvTitle *items, int n, int total, void *ud) {
  (void)total;
  if ((unsigned)(uintptr_t)ud != S.gen) { free(items); return; }
  S.loading = 0; S.failed = !items;
  if (!items) { S.askAt = app_now() + RETRY; return; }
  free(S.items); S.items = items; S.n = n; S.idx = 0; tween_set(&S.y, 0);
  snprintf(S.shown, sizeof S.shown, "%s", S.asked);
  if (S.zone == 1 && !n) S.zone = 0;
}
static const char *words(void) { const char *q = S.q; while (*q == ' ') q++; return q; }
static void ask(void) {
  S.askAt = 0; S.gen++; S.loading = 0;
  if (!*words()) { S.failed = 0; free(S.items); S.items = NULL; S.n = S.idx = 0; S.shown[0] = 0; return; }
  S.loading = 1; snprintf(S.asked, sizeof S.asked, "%s", S.q); cavea_search(words(), found, (void *)(uintptr_t)S.gen);
}
static void changed(void) { S.askAt = *words() ? app_now() + WAIT : app_now(); }
static void enter(const void *params) {
  (void)params;
  const char *l = store_get("contentLang", "en");
  if (strcmp(S.lang, l) || S.who != cavea_account_serial()) { /* the first time, or another language, signed in or out */
    if (strcmp(S.lang, l)) { S.kb = (Kb){ .ka = !strcmp(l, "ka") }; }
    snprintf(S.lang, sizeof S.lang, "%s", l); S.signedIn = cavea_signed_in();
    if (S.who != cavea_account_serial()) S.q[0] = 0; /* (another account: not its words) */
    S.who = cavea_account_serial(); S.zone = S.signedIn ? 0 : 2; ask();
  }
  tween_set(&S.in, 0); tween_to(&S.in, 1, 0.42f, EASE_CSS_EASE); tween_set(&S.dim, 1);
#ifdef SB_MAC
  SDL_StartTextInput(); /* (the Mac's keyboard types too; on the TV this would open its own over the page) */
#endif
}
static void leave(void) {
#ifdef SB_MAC
  SDL_StopTextInput();
#endif
}
static void text(const char *u) {
  if (!S.signedIn || (unsigned char)*u < 32 || *u == 127) return;
  char low[32]; snprintf(low, sizeof low, "%s", u);
  for (char *p = low; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32;
  tabs_off(); S.zone = 0; if (kb_type(S.q, 96, low)) changed();
}

static void scroll(void) { int r = S.idx / COLS; tween_to(&S.y, r > 1 ? (float)(r - 1) : 0, 0.4f, EASE_ROW); }
static int key(int k) {
  if (k == K_DEL) { if (kb_erase(S.q)) changed(); return 1; }
  if (tabs_on()) return tabs_key(k);
  if (S.zone == 2) {
    if (k == K_OK) { app_go(SCR_LOGIN, NULL); return 1; }
    if (k == K_UP) { tabs_focus(); return 1; }
    if (k == K_BACK) return 0;
    nudge_start(&S.nudge, k); return 1;
  }
  if (S.zone == 0) {
    if (k == K_BACK) return 0;
    int was = kb_key(&S.kb, k, S.q, 96);
    if (was == KB_TYPED) changed();
    if (was != KB_EDGE) return 1;
    if (k == K_UP) tabs_focus(); else if (k == K_RIGHT && S.n) S.zone = 1; else nudge_start(&S.nudge, k);
    return 1;
  }
  int c = S.idx % COLS;
  switch (k) {
  case K_LEFT: if (c) S.idx--; else { S.zone = 0; return 1; } break;
  case K_RIGHT: if (c < COLS - 1 && S.idx < S.n - 1) S.idx++; else nudge_start(&S.nudge, k); break;
  case K_UP: if (S.idx < COLS) { tabs_focus(); return 1; } S.idx -= COLS; break;
  case K_DOWN:
    if (S.idx / COLS == (S.n - 1) / COLS) { nudge_start(&S.nudge, k); return 1; }
    S.idx = S.idx + COLS < S.n ? S.idx + COLS : S.n - 1; break;
  case K_OK: if (S.idx < S.n) app_go(SCR_TITLE, &S.items[S.idx]); return 1;
  case K_BACK: S.zone = 0; return 1;
  default: return 0;
  }
  scroll();
  return 1;
}
static void ptr_key(int r, int c) { tabs_off(); S.zone = 0; S.kb.r = r; S.kb.c = c; }
static void ptr_card(int i, int u) { (void)u; if (i < S.n) { tabs_off(); S.zone = 1; S.idx = i; } }
static void ptr_sign(int a, int u) { (void)a; (void)u; tabs_off(); S.zone = 2; }

static void tick(float dt) {
  tabs_tick(dt);
  if (S.who != cavea_account_serial() && app_screen() == SCR_SEARCH) enter(NULL);
  if (S.askAt > 0 && app_now() >= S.askAt) ask();
  tween_to(&S.dim, S.loading || S.askAt > 0 || S.failed ? 0.45f : 1, 0.2f, EASE_CSS_EASE);
  kb_tick(&S.kb, dt); tween_tick(&S.y, dt); tween_tick(&S.in, dt); tween_tick(&S.dim, dt);
  nudge_tick(&S.nudge, dt);
}

static void draw_keys(void) {
  int on = !tabs_on() && S.zone == 0;
  kb_draw(&S.kb, S.q, tr("Films and series"), "search", LEFT, TOP, on, on ? nudge_x(&S.nudge) : 0, on ? nudge_y(&S.nudge) : 0, ptr_key);
}
static void draw_found(void) {
  char h[320] = "";
  if (S.failed) snprintf(h, sizeof h, "%s", tr("cavea.plus did not answer"));
  else if (S.shown[0]) snprintf(h, sizeof h, tr(S.n ? "Results for “%s”" : "Nothing found for “%s”"), S.shown);
  else if (!S.loading) snprintf(h, sizeof h, "%s", tr("Type a name, in Georgian or English"));
  if (h[0]) text_draw(h, GX, TOP - 6, 26, 600, WHITE_A(190), 0, SB_W - LEFT - GX - 60, ALIGN_LEFT);
  if (S.loading) ui_spinner(SB_W - LEFT - 18, TOP + 10, 14, 1);
  gfx_clip_push(GX - 24, GRID_Y - 18, SB_W - GX + 24, SB_H - GRID_Y + 18); gfx_opacity_push(S.dim.v);
  for (int i = 0; i < S.n; i++) {
    float x = GX + (i % COLS) * (PW + GAP), y = GRID_Y + (i / COLS - S.y.v) * ROW_H;
    if (y > SB_H || y + ROW_H < GRID_Y - 18) continue;
    float a = y < GRID_Y - 1 ? 1 - (GRID_Y - y) / ROW_H * 2.2f : 1;
    if (a <= 0) continue;
    const CvTitle *t = &S.items[i]; int f = !tabs_on() && S.zone == 1 && i == S.idx; float nx = f ? nudge_x(&S.nudge) : 0, ny = f ? nudge_y(&S.nudge) : 0;
    ui_card(t->poster, x + nx, y + ny, PW, PH, 14, f, a);
    ui_access_badge(t->access, t->bought, x + nx + 10, y + ny + 10, 30, a);
    text_draw(t->name, x + 2 + nx, y + PH + 18 + ny, 24, 600, WHITE_A((int)((f ? 255 : 205) * a)), 0, PW - 4, ALIGN_LEFT);
    if (a > 0.6f) hit_add(x, y, PW, PH + 50, ptr_card, i, 0);
  }
  gfx_opacity_pop(); gfx_clip_pop();
}
static void draw(void) {
  ui_glows(1);
  tabs_draw();
  tabs_page_push(); gfx_offset_push(0, 22 * (1 - S.in.v));
  if (!S.signedIn) {
    text_draw(tr("Sign in to search"), SB_W / 2, SB_H / 2 - 70, 44, 700, WHITE_A(255), 0, 1400, ALIGN_CENTER);
    const char *l = tr("Sign in"); float w = ui_button_w(l, NULL), f = !tabs_on();
    ui_button(l, NULL, SB_W / 2 - w / 2 + (f ? nudge_x(&S.nudge) : 0), SB_H / 2 + 10, 72, f);
    hit_add(SB_W / 2 - w / 2, SB_H / 2 + 10, w, 72, ptr_sign, 0, 0);
  } else { draw_keys(); draw_found(); }
  gfx_offset_pop(); tabs_page_pop();
  tabs_draw_over();
}

static Screen Sc = { .enter = enter, .leave = leave, .key = key, .text = text, .tick = tick, .draw = draw };
Screen *search_screen(void) { return &Sc; }
