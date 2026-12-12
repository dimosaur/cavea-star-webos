/* SPDX-License-Identifier: GPL-3.0-only */
/* Settings, in StremioOrigin's look cut down to Cavea's few: one see-through panel, its rows under a heading, one
   accent highlight gliding from row to row; Left / Right change a value (its dots under it, the chosen one long),
   OK flips a switch or does the row's action. Signing out asks a second OK. */
#include "screens/screens.h"
#include "screens/common.h"
#include "core/app.h"
#include "core/cavea.h"
#include "core/hit.h"
#include "core/keys.h"
#include "core/store.h"
#include "core/tr.h"
#include "platform/plat.h"
#include "ui/gfx.h"
#include "ui/glass.h"
#include "ui/text.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define PNW 1040.0f
#define PNX ((SB_W - PNW) / 2)
#define WY 170.0f
#define CLX (PNX + 30)
#define CLW (PNW - 60)
#define HEADH 46.0f
#define ROW_H 96.0f
#define ROWGAP 4.0f

typedef struct { const char *v, *lb; } Opt;
static const Opt LANGS[] = { { "ka", "ქართული" }, { "en", "English" } }; /* (cavea.plus has nothing in other languages) */
#define NLANG 2
enum { R_ACCOUNT, R_PROFILE, R_LANG, R_NEXT, R_LOG, R_ABOUT, R_N };

static struct {
  int idx, rows[R_N], n; /* the rows shown (Profile with more than one) */
  int choosing;
  double confirmUntil; /* Sign out pressed once: a second OK until then signs out */
  Tween hlY, hlA, swK, swL, dotP;
  double enterAt, vAt; int vDir;
  Nudge nudge;
} S;

static const char *row_label(int i) {
  switch (i) {
  case R_ACCOUNT: return cavea_signed_in() ? tr("Account") : tr("Not signed in");
  case R_PROFILE: return tr("Profile");
  case R_LANG: return tr("Language");
  case R_NEXT: return tr("Play the next episode by itself");
  case R_LOG: return tr("Debug log");
  default: return "Cavea Star";
  }
}
static const char *row_desc(int i) {
  static char who[160];
  switch (i) {
  case R_ACCOUNT:
    if (!cavea_signed_in()) return tr("Sign in with your cavea.plus account to watch");
    if (!cavea_user_name()[0]) return tr("Signed in with your cavea.plus account");
    snprintf(who, sizeof who, tr("Signed in as %s"), cavea_user_name());
    return who;
  case R_PROFILE: return tr("Whose progress and Continue Watching");
  case R_LANG: return tr("The app, and cavea.plus's titles and descriptions");
  case R_NEXT: return tr("Counts down at the end, then plays it");
  case R_LOG: return tr("For bug reports. Stays on this TV; may show what was played");
  default: return tr("A cavea.plus app for LG TVs. Free software under GPL-3.0");
  }
}
static int lang_idx(void) {
  const char *v = store_get("contentLang", "en");
  for (int i = 0; i < NLANG; i++) if (!strcmp(LANGS[i].v, v)) return i;
  return 1;
}
static int prof_idx(const CvProfile *p, int n) {
  for (int i = 0; i < n; i++) if (!strcmp(p[i].id, cavea_profile_id())) return i;
  return 0;
}
static void build_rows(void) {
  int np; cavea_profiles(&np); S.n = 0;
  S.rows[S.n++] = R_ACCOUNT;
  if (np > 1) S.rows[S.n++] = R_PROFILE;
  S.rows[S.n++] = R_LANG; S.rows[S.n++] = R_NEXT; S.rows[S.n++] = R_LOG; S.rows[S.n++] = R_ABOUT;
  if (S.idx >= S.n) S.idx = S.n - 1;
}
static void profile_chosen(int ok, const char *err, void *ud) {
  (void)ud; S.choosing = 0;
  char m[128]; snprintf(m, sizeof m, tr("Watching as %s"), cavea_user_name());
  app_toast(ok ? m : tr(err));
}
static void set_profile(int d) {
  int np; const CvProfile *p = cavea_profiles(&np);
  if (np < 2 || S.choosing) return;
  S.choosing = 1; S.vAt = app_now(); S.vDir = d;
  cavea_choose_profile(p[(prof_idx(p, np) + d + np) % np].id, profile_chosen, NULL);
}
static int log_on(void) { return !strcmp(store_get("debugLog", "false"), "true"); }
static void set_log(int on) { store_set("debugLog", on ? "true" : "false"); plat_log(on); }
static int next_on(void) { return strcmp(store_get("autoNext", "true"), "false") != 0; }

static void enter(const void *params) {
  (void)params;
  S.idx = 0; S.confirmUntil = 0; build_rows(); S.enterAt = app_now(); S.vAt = -10;
  tween_set(&S.hlY, 0); tween_set(&S.hlA, 1); tween_set(&S.swK, (float)next_on()); tween_set(&S.swL, (float)log_on()); tween_set(&S.dotP, (float)lang_idx());
}
static void set_lang(int d) {
  int i = (lang_idx() + d + NLANG) % NLANG;
  store_set("contentLang", LANGS[i].v);
  S.vAt = app_now(); S.vDir = d;
}
static void set_next(int on) { store_set("autoNext", on ? "true" : "false"); }
static void account(void) {
  if (!cavea_signed_in()) { app_go(SCR_LOGIN, NULL); return; }
  if (app_now() < S.confirmUntil) { S.confirmUntil = 0; cavea_logout(); app_toast(tr("Signed out")); return; }
  S.confirmUntil = app_now() + 4;
}
static void ptr_row(int j, int u) { (void)u; if (j < S.n && j != S.idx) { S.idx = j; S.confirmUntil = 0; } } /* (pointed at: a click is OK on it) */
static int key(int k) {
  if (k == K_BACK) return 0;
  if (k != K_OK) S.confirmUntil = 0;
  int r = S.rows[S.idx];
  switch (k) {
  case K_UP: if (S.idx > 0) S.idx--; else nudge_start(&S.nudge, k); return 1;
  case K_DOWN: if (S.idx < S.n - 1) S.idx++; else nudge_start(&S.nudge, k); return 1;
  case K_LEFT: case K_RIGHT:
    if (r == R_LANG) set_lang(k == K_RIGHT ? 1 : -1);
    else if (r == R_PROFILE) set_profile(k == K_RIGHT ? 1 : -1);
    else if (r == R_NEXT) set_next(k == K_RIGHT);
    else if (r == R_LOG) set_log(k == K_RIGHT);
    else nudge_start(&S.nudge, k);
    return 1;
  case K_OK:
    if (r == R_ACCOUNT) account();
    else if (r == R_PROFILE) set_profile(1);
    else if (r == R_LANG) set_lang(1);
    else if (r == R_NEXT) set_next(!next_on());
    else if (r == R_LOG) set_log(!log_on());
    return 1;
  default: return 0;
  }
}
static void tick(float dt) {
  build_rows(); /* (signing in or out changes them) */
  tween_to(&S.hlY, S.idx * (ROW_H + ROWGAP), 0.24f, EASE_SNAP);
  tween_to(&S.swK, (float)next_on(), 0.26f, EASE_SNAP);
  tween_to(&S.swL, (float)log_on(), 0.26f, EASE_SNAP);
  tween_to(&S.dotP, (float)lang_idx(), 0.2f, EASE_SNAP);
  tween_tick(&S.hlY, dt); tween_tick(&S.hlA, dt); tween_tick(&S.swK, dt); tween_tick(&S.swL, dt); tween_tick(&S.dotP, dt);
  nudge_tick(&S.nudge, dt);
  if (S.confirmUntil && app_now() >= S.confirmUntil) S.confirmUntil = 0;
}

static void draw_value(const char *v, float R, float y, float h, int f, int dots, int n, float at) {
  float ve = (float)(app_now() - S.vAt), va = 1, vd = 0;
  if (dots && ve < 0.18f) { float e = ease_apply(EASE_SNAP, ve / 0.18f); va = e; vd = 16 * S.vDir * (1 - e); }
  float vy = y + h / 2 - 17 - (dots ? 8 : 0);
  uint32_t on = f ? ACC_FG : ACC3 | 0xff000000u, offc = f ? col_alpha(ACC_FG, 0.3f) : WHITE_A(56);
  gfx_opacity_push(va); text_draw(v, R + vd, vy + (34 - text_line_height(26)) / 2, 26, 600, on, 0, 0, ALIGN_RIGHT); gfx_opacity_pop();
  if (!dots) return;
  /* where it stands among its choices: a dot each, the chosen one long */
  float dw = 6, lw = 16, g = 5, tot = (n - 1) * (dw + g) + lw, x0 = R - tot, xx = 0, dy = y + h / 2 + 13;
  for (int j = 0; j < n; j++) {
    float k = fmaxf(0, 1 - fabsf(j - at)), w = dw + (lw - dw) * k;
    gfx_rrect(x0 + xx, dy, w, 6, 3, col_mix(offc, on, k)); xx += w + g;
  }
}
static void draw(void) {
  ui_logo(100, 60, 52);
  float et = (float)(app_now() - S.enterAt), fa = et < 0.42f ? ease_apply(EASE_CSS_EASE, et / 0.42f) : 1, fy = 22 * (1 - fa);
  float ph = 34 + HEADH + 18 + S.n * (ROW_H + ROWGAP) - ROWGAP + 30;
  gfx_opacity_push(fa); gfx_offset_push(0, fy);
  /* the panel: see-through, glassy */
  gfx_rrect(PNX, WY, PNW, ph, 24, RGBA(21, 19, 28, 150)); gfx_rrect_v(PNX, WY, PNW, ph, 24, WHITE_A(10), WHITE_A(0)); gfx_ring(PNX, WY, PNW, ph, 24, 1, WHITE_A(22));
  float top = WY + 34;
  text_draw(tr("Settings"), CLX + 24, top + (HEADH - text_line_height(38)) / 2, 38, 700, WHITE_A(255), -0.5f, CLW - 48, ALIGN_LEFT);
  float y0 = top + HEADH + 18;
  int out = S.rows[S.idx] == R_ACCOUNT && cavea_signed_in();
  lglass_tint(CLX, y0 + S.hlY.v, CLW, ROW_H, 16, out ? RGB(0xc7, 0x5a, 0x5a) : ACC | 0xff000000u, S.hlA.v);
  int np; const CvProfile *pr = cavea_profiles(&np);
  for (int j = 0; j < S.n; j++) {
    int i = S.rows[j], f = j == S.idx; float y = y0 + j * (ROW_H + ROWGAP), nx = f ? nudge_x(&S.nudge) : 0, ny = f ? nudge_y(&S.nudge) : 0;
    float L = CLX + 24 + nx, R = CLX + CLW - 24 + nx; y += ny;
    uint32_t lc = f ? ACC_FG : WHITE_A(255), dc = f ? col_alpha(ACC_FG, 0.85f) : WHITE_A(199);
    float rw = 0;
    if (i == R_ACCOUNT) {
      const char *v = !cavea_signed_in() ? tr("Sign in") : S.confirmUntil ? tr("Press OK again to sign out") : tr("Sign out");
      uint32_t vc = f ? ACC_FG : cavea_signed_in() ? RGB(0xef, 0x8f, 0x8a) : ACC3 | 0xff000000u;
      text_draw(v, R, y + (ROW_H - text_line_height(26)) / 2, 26, 600, vc, 0, 0, ALIGN_RIGHT);
      rw = text_width(v, 26, 600, 0) + 24;
    } else if (i == R_PROFILE) { int pi = prof_idx(pr, np); draw_value(S.choosing ? "…" : pr[pi].name, R, y, ROW_H, f, 1, np, (float)pi); rw = 260; }
    else if (i == R_LANG) { draw_value(LANGS[lang_idx()].lb, R, y, ROW_H, f, 1, NLANG, S.dotP.v); rw = 220; }
    else if (i == R_NEXT || i == R_LOG) { float k = i == R_LOG ? S.swL.v : S.swK.v; lglass_switch(R - 64, y + ROW_H / 2 - 18, 64, 36, k, k, f); rw = 64 + 24; }
    hit_add(CLX, y0 + j * (ROW_H + ROWGAP), CLW, ROW_H, ptr_row, j, 0);
    text_draw(row_label(i), L, y + 16 + (34 - text_line_height(28)) / 2, 28, 600, lc, -0.2f, CLW - 48 - rw, ALIGN_LEFT);
    text_draw(row_desc(i), L, y + 16 + 34 + 4 + (30 - text_line_height(24)) / 2, 24, 400, dc, 0, CLW - 48 - rw, ALIGN_LEFT);
  }
  gfx_offset_pop(); gfx_opacity_pop();
}

static Screen Sc = { .enter = enter, .key = key, .tick = tick, .draw = draw };
Screen *settings_screen(void) { return &Sc; }
