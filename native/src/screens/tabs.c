/* SPDX-License-Identifier: GPL-3.0-only */
#include "screens/tabs.h"
#include "screens/common.h"
#include "screens/whos.h"
#include "core/app.h"
#include "core/cavea.h"
#include "core/hit.h"
#include "core/keys.h"
#include "core/tr.h"
#include "ui/gfx.h"
#include "ui/glass.h"
#include "ui/icon.h"
#include "ui/text.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define CY 86.0f /* the bar's middle */
#define CAP_H 74.0f
#define TAB_H 58.0f
#define SIDE_H 64.0f
#define PX 30
#define EDGE 100.0f
#define ICON_W 76.0f
#define NAME_MAX 300.0f
#define FACE 46.0f
#define SC 84.0f /* the pictures under the bar */
#define SG 34.0f
#define LIST_EVERY 300 /* s; whether the watchlist has something: asked again (the website changes it too) */
#define LIST_RETRY 15
#define WAIT 0.15f /* on the way past a tab: its page is not opened */
enum { T_SETTINGS, T_SEARCH, T_FILMS, T_HOME, T_SERIES, T_LIST, T_WHO, T_N };

static struct {
  int on, idx, want /* the page about to open, -1 none */;
  double at, listAt /* the watchlist asked about next */; unsigned listOf; /* and whose it was */
  float x[T_N], w[T_N], clockX; char clock[16]; int face;
  Tween px, pw, pill, lit;
  float stretch, lastX;
  Nudge nudge;
  int dir; Timer1 in; /* the page gliding in, and from which side (0: only fading) */
  /* the other profiles' pictures, floating under the name; the page of them all last */
  struct { int open, sel, n, idx[CV_MAX_PROFILES], wait /* chosen, cavea.plus asked */; double at; Tween in; Spring g[CV_MAX_PROFILES + 1]; } st;
  struct { float x, y, d; Timer1 t; } fly; /* a picture on its way to the bar */
} B = { .idx = T_HOME, .want = -1 };

static int listed(void) { return cavea_watchlist_any(); } /* an empty watchlist has no tab */
static int last_tab(void) { return listed() ? T_LIST : T_SERIES; }
static int is_tab(int i) { return i >= T_FILMS && i <= T_LIST; }
static Scr scr_of(int i) { return i == T_FILMS ? SCR_FILMS : i == T_SERIES ? SCR_SERIES : i == T_LIST ? SCR_WATCHLIST : i == T_SEARCH ? SCR_SEARCH : i == T_SETTINGS ? SCR_SETTINGS : SCR_HOME; }
static int page(void) {
  Scr s = app_screen();
  return s == SCR_FILMS ? T_FILMS : s == SCR_SERIES ? T_SERIES : s == SCR_WATCHLIST ? T_LIST : s == SCR_SEARCH ? T_SEARCH : s == SCR_SETTINGS ? T_SETTINGS : T_HOME;
}
static const char *label(int i) { return i == T_FILMS ? tr("Films") : i == T_HOME ? tr("Home") : i == T_LIST ? tr("Watchlist") : tr_as("tab:Series", "Series"); }
static const char *who(void) { return !cavea_signed_in() ? tr("Sign in") : cavea_user_name()[0] ? cavea_user_name() : tr("Account"); }

int tabs_on(void) { return B.on; }
void tabs_focus(void) { B.on = 1; B.idx = page(); B.want = -1; }
void tabs_off(void) { B.on = B.st.open = 0; B.want = -1; tween_set(&B.st.in, 0); }
static void open_page(int i) {
  B.want = -1;
  int p = page();
  if (i == p) return;
  B.dir = !is_tab(i) ? 0 : i > p ? 1 : -1; timer_start(&B.in, 0.34f);
  if (!is_tab(i) && is_tab(p)) app_go(scr_of(i), NULL); /* (Back from Search and Settings: the page they were opened from) */
  else app_tab(scr_of(i));
}
static void flush(void) { if (B.want >= 0) open_page(B.want); }

/* ---- the profiles ---- */
static float face_x(void) { return B.x[T_WHO] + 9 + FACE / 2; }
static float strip_x(int i) { return face_x() - i * (SC + SG); } /* from the name outward */
#define STRIP_Y (CY + SIDE_H / 2 + 30 + SC / 2)
void tabs_fly(float x, float y, float d) { B.fly.x = x; B.fly.y = y; B.fly.d = d; timer_start(&B.fly.t, 0.62f); }
static void strip_close(void) { if (B.st.open) { B.st.open = 0; tween_to(&B.st.in, 0, 0.18f, EASE_CSS_EASE); } }
static void chosen(int ok, const char *err, void *ud) {
  (void)ud; B.st.wait = 0;
  if (!ok) { app_toast(tr(err)); return; }
  if (B.st.open) { tabs_fly(strip_x(B.st.sel), STRIP_Y, SC * 1.12f); B.st.open = 0; tween_set(&B.st.in, 0); }
  char m[256]; snprintf(m, sizeof m, tr("Watching as %s"), cavea_user_name()); app_toast(m);
}
static void who_ok(void) {
  int n; const CvProfile *p = cavea_profiles(&n);
  if (!cavea_signed_in()) { tabs_off(); app_go(SCR_LOGIN, NULL); return; }
  if (!n || B.st.wait) return;
  B.st.n = 0; for (int i = 0; i < n; i++) if (strcmp(p[i].id, cavea_profile_id())) B.st.idx[B.st.n++] = i; /* (the one watching is in the bar already) */
  B.st.open = 1; B.st.sel = 0; B.st.at = app_now(); tween_set(&B.st.in, 0); tween_to(&B.st.in, 1, 0.22f, EASE_OUT);
  for (int i = 0; i <= CV_MAX_PROFILES; i++) { B.st.g[i].s = 1; B.st.g[i].v = 0; }
}
static void strip_key(int k) {
  int n; const CvProfile *p = cavea_profiles(&n);
  if (B.st.wait) return;
  if (k == K_LEFT && B.st.sel < B.st.n) B.st.sel++;
  else if (k == K_RIGHT && B.st.sel > 0) B.st.sel--;
  else if (k == K_BACK || k == K_UP || k == K_DOWN) strip_close();
  else if (k == K_OK) {
    if (B.st.sel == B.st.n) { tabs_off(); whos_open(); }
    else if (B.st.idx[B.st.sel] < n) { B.st.wait = 1; cavea_choose_profile(p[B.st.idx[B.st.sel]].id, chosen, NULL); }
  } else nudge_start(&B.nudge, k);
}

int tabs_key(int k) {
  if (B.st.open) { strip_key(k); return 1; }
  switch (k) {
  case K_LEFT: case K_RIGHT: {
    int i = B.idx + (k == K_RIGHT ? 1 : -1);
    if (i == T_LIST && !listed()) i += k == K_RIGHT ? 1 : -1;
    if (i < 0 || i >= T_N) { nudge_start(&B.nudge, k); return 1; }
    B.idx = i; B.want = is_tab(i) && i != page() ? i : -1; B.at = app_now() + WAIT;
    return 1;
  }
  case K_OK:
    if (B.idx == T_WHO) { who_ok(); return 1; }
    open_page(B.idx); tabs_off(); return 1;
  case K_DOWN: flush(); tabs_off(); return 1;
  case K_UP: nudge_start(&B.nudge, k); return 1;
  case K_BACK:
    if (page() == T_HOME) return 0;
    if (!is_tab(page())) { tabs_off(); return 0; }
    open_page(T_HOME); B.idx = T_HOME; return 1;
  default: return 0;
  }
}
static void ptr_tab(int i, int u) { (void)u; if (B.st.open) return; B.on = 1; B.idx = i; B.want = -1; } /* (pointed at: a click is OK on it) */
static void ptr_strip(int i, int u) { (void)u; if (!B.st.wait) B.st.sel = i; }
static void ptr_none(int a, int u) { (void)a; (void)u; }
static void ptr_close(int a, int u) { (void)a; (void)u; if (!B.st.wait) strip_close(); }

static void list_checked(int ok, const char *err, void *ud) { (void)err; (void)ud; B.listAt = app_now() + (ok ? LIST_EVERY : LIST_RETRY); }
static void list_tick(void) {
  if (cavea_signed_in() && cavea_profile_id()[0] && (B.listOf != cavea_profile_serial() || app_now() >= B.listAt)) {
    B.listOf = cavea_profile_serial(); B.listAt = app_now() + LIST_EVERY; cavea_watchlist_check(list_checked, NULL);
  }
  if (listed()) return;
  if (B.want == T_LIST) B.want = -1;
  if (page() == T_LIST) open_page(T_HOME); /* (emptied while it showed) */
  if (B.idx == T_LIST) B.idx = page();
}
void tabs_tick(float dt) {
  list_tick();
  if (B.want >= 0 && app_now() >= B.at) flush();
  nudge_tick(&B.nudge, dt); timer_tick(&B.in, dt); timer_tick(&B.fly.t, dt); tween_tick(&B.st.in, dt);
  for (int i = 0; i <= B.st.n; i++) spring_step(&B.st.g[i], B.st.open && i == B.st.sel ? 1.14f : 1, dt);
  tween_tick(&B.px, dt); tween_tick(&B.pw, dt); tween_tick(&B.pill, dt); tween_tick(&B.lit, dt);
  lglass_stretch(&B.stretch, &B.lastX, B.px.v, dt);
}
void tabs_page_push(void) {
  float k = ease_apply(EASE_SNAP, timer_x(&B.in));
  gfx_offset_push(B.dir * 90 * (1 - k), 0); gfx_opacity_push(k);
}
void tabs_page_pop(void) { gfx_opacity_pop(); gfx_offset_pop(); }

static void layout(void) {
  for (int i = T_SETTINGS; i <= T_SEARCH; i++) { B.x[i] = EDGE + 3 + i * ICON_W; B.w[i] = ICON_W; }
  time_t now = time(NULL); ui_clock(now, B.clock, sizeof B.clock);
  char wide[16]; snprintf(wide, sizeof wide, "%s", B.clock); for (char *c = wide; *c; c++) if (*c >= '0' && *c <= '9') *c = '0'; /* (the same width all hour) */
  B.clockX = SB_W - EDGE - 26 - text_width(wide, 28, 600, 0);
  B.face = prof_now() != NULL;
  B.w[T_WHO] = fminf(text_width(who(), 28, 700, 0), NAME_MAX) + (B.face ? 9 + FACE + 12 + 24 : 52);
  B.x[T_WHO] = B.clockX - 22 - B.w[T_WHO];
  int last = last_tab(); float tot = 8 * (last - T_FILMS);
  for (int i = T_FILMS; i <= last; i++) { B.w[i] = text_width(label(i), PX, 700, 0) + 68; tot += B.w[i]; }
  float x = fminf((SB_W - tot) / 2, B.x[T_WHO] - 3 - 24 - 8 - tot); /* in the middle, but clear of a long name */
  for (int i = T_FILMS; i <= last; i++) { B.x[i] = x; x += B.w[i] + 8; }
}
static void hairline(float x) { gfx_rrect(x - 0.75f, CY - 14, 1.5f, 28, 0.75f, WHITE_A(56)); }
static int bare; /* for a small Home: its tabs left out, nothing focused, nothing moving */
void tabs_draw_bare(void) { bare = 1; tabs_draw(); bare = 0; }
void tabs_draw(void) {
  layout();
  float nx = B.st.open ? 0 : nudge_x(&B.nudge), ny = B.st.open ? 0 : nudge_y(&B.nudge);
  int f = B.on && !bare ? B.idx : -1, p = page();
  if (!bare) tween_to(&B.lit, B.on ? 1 : 0, 0.3f, EASE_CSS_EASE);
  float lit = 0.85f + 0.3f * B.lit.v, whoX = B.x[T_WHO] - 3;
  ui_glass(EDGE, CY - SIDE_H / 2, 2 * ICON_W + 6, SIDE_H, SIDE_H / 2, lit, 1);
  if (!bare) ui_glass(B.x[T_FILMS] - 8, CY - CAP_H / 2, B.x[last_tab()] + B.w[last_tab()] + 8 - (B.x[T_FILMS] - 8), CAP_H, CAP_H / 2, lit, 0);
  ui_glass(whoX, CY - SIDE_H / 2, SB_W - EDGE - whoX, SIDE_H, SIDE_H / 2, lit, 2);
  hairline(B.x[T_SEARCH]); hairline(B.clockX - 16);
  if (!B.on && !bare) { /* the page shown, the focus elsewhere: a softer piece of glass */
    gfx_rrect(B.x[p], CY - TAB_H / 2, B.w[p], TAB_H, TAB_H / 2, WHITE_A(24)); gfx_ring(B.x[p], CY - TAB_H / 2, B.w[p], TAB_H, TAB_H / 2, 1, WHITE_A(56));
  }
  if (f >= 0) { /* the focus appears in place, then glides */
    if (B.pill.v < 0.01f) { tween_set(&B.px, B.x[f]); tween_set(&B.pw, B.w[f]); B.lastX = B.x[f]; }
    else { tween_to(&B.px, B.x[f], GLIDE_DUR, GLIDE_EASE); tween_to(&B.pw, B.w[f], GLIDE_DUR, GLIDE_EASE); }
  }
  if (!bare) tween_to(&B.pill, f >= 0 ? 1 : 0, 0.2f, EASE_CSS_EASE);
  if (B.pill.v > 0.001f && !bare) { /* drawn out as it moves, round again as it lands */
    float sw = B.pw.v * (1 + 0.22f * B.stretch), sh = TAB_H * (1 - 0.1f * B.stretch);
    lglass_accent(B.px.v + B.pw.v / 2 - sw / 2 + nx, CY - sh / 2 + ny, sw, sh, sh / 2, B.pill.v);
  }
  for (int i = 0; i < T_N; i++) {
    if ((bare && is_tab(i)) || (i == T_LIST && !listed())) continue;
    int on = i == f || (!B.on && !bare && i == p); float dx = i == f ? nx : 0, dy = i == f ? ny : 0, cx = B.x[i] + B.w[i] / 2 + dx;
    if (i <= T_SEARCH) icon_draw(i == T_SEARCH ? "nav_search" : "nav_set", cx - 16, CY - 16 + dy, 32, WHITE_A(on ? 255 : 205));
    else if (i == T_WHO) {
      if (B.face && (!B.fly.t.on || bare)) prof_draw(prof_now(), face_x() + dx, CY + dy, FACE, 1);
      text_draw(who(), B.face ? B.x[i] + 9 + FACE + 12 + dx : B.x[i] + 26 + dx, CY - text_line_height(28) / 2.0f + dy, 28, on ? 700 : 600, WHITE_A(on ? 255 : 225), 0, NAME_MAX, ALIGN_LEFT);
    }
    else text_draw(label(i), cx, CY - text_line_height(PX) / 2.0f + dy, PX, on ? 700 : 500, WHITE_A(on ? 255 : 190), 0, 0, ALIGN_CENTER);
    hit_add(B.x[i], CY - CAP_H / 2, B.w[i], CAP_H, ptr_tab, i, 0);
  }
  text_draw(B.clock, B.clockX, CY - text_line_height(28) / 2.0f, 28, 600, WHITE_A(225), 0, 0, ALIGN_LEFT);
}
static void strip_draw(void) {
  int n; const CvProfile *p = cavea_profiles(&n); float a = B.st.in.v; double t = app_now() - B.st.at;
  if (!n) { B.st.open = 0; tween_set(&B.st.in, 0); return; } /* (signed out meanwhile) */
  if (B.st.open) hit_add_act(0, 0, SB_W, SB_H, ptr_none, ptr_close, 0, 0);
  gfx_rrect_v(0, 0, SB_W, 460, 0, BLACK_A((int)(150 * a)), BLACK_A(0)); /* a shade, so the names are read over any picture */
  tabs_draw();
  if (B.st.open) hit_add_act(0, 0, SB_W, SB_H, ptr_none, ptr_close, 0, 0);
  for (int i = 0; i <= B.st.n; i++) {
    int f = i == B.st.sel; float e = B.st.open ? ease_apply(EASE_OUT_BACK, clampf((float)((t - 0.035 * i) / 0.26), 0, 1)) : a, x = strip_x(i) + (f ? nudge_x(&B.nudge) : 0), d = SC * B.st.g[i].s * (0.7f + 0.3f * e);
    if (f && B.st.wait) d *= 1 + 0.04f * sinf((float)fmod(app_now(), 100) * 8);
    gfx_opacity_push(clampf(e, 0, 1) * a * (B.st.wait && !f ? 0.4f : 1));
    int live = gfx_live_shapes(1);
    gfx_shadow(x - d / 2, STRIP_Y - d / 2 + 8, d, d, d / 2, 22, BLACK_A(90));
    if (i < B.st.n) prof_draw(&p[B.st.idx[i]], x, STRIP_Y, d, 1); else gfx_circle(x, STRIP_Y, d / 2, f ? RGBA(92, 84, 112, 255) : RGBA(58, 52, 74, 235));
    if (f) gfx_ring_out(x - d / 2 - 4, STRIP_Y - d / 2 - 4, d + 8, d + 8, d / 2 + 4, 3, WHITE_A(240));
    gfx_live_shapes(live);
    if (i == B.st.n) icon_draw("wn_people", x - 18, STRIP_Y - 18, 36, WHITE_A(f ? 255 : 200));
    text_draw(i < B.st.n ? p[B.st.idx[i]].name : tr("Profiles"), x, STRIP_Y + SC / 2 + 16, 22, f ? 700 : 500, WHITE_A(f ? 255 : 190), 0, SC + SG - 6, ALIGN_CENTER);
    if (B.st.open) hit_add(strip_x(i) - (SC + SG) / 2, STRIP_Y - SC / 2, SC + SG, SC + 44, ptr_strip, i, 0);
    gfx_opacity_pop();
  }
}
void tabs_draw_over(void) {
  if (B.st.open || B.st.in.v > 0.01f) strip_draw();
  if (B.fly.t.on && B.face) { /* the chosen picture flies to its place in the bar */
    float k = ease_apply(EASE_IN_OUT, timer_x(&B.fly.t)), x = B.fly.x + (face_x() - B.fly.x) * k, y = B.fly.y + (CY - B.fly.y) * k, d = B.fly.d + (FACE - B.fly.d) * k;
    prof_draw(prof_now(), x, y, d, 1);
  }
}
