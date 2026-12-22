/* SPDX-License-Identifier: GPL-3.0-only */
/* Settings, as StremioOrigin's: the categories in groups at the left, the focused one's settings on a glassy panel beside
   it, one highlight gliding over each side. Left and Right go through a setting's choices at once (dots under the value
   tell where it stands), OK opens them all in the panel's place; a switch turns over. How Home and the player look is set
   in their studios: their pages show them playing by themselves, OK opens them. Sign out, last and under a line, is
   itself the button and asks a second OK. */
#include "screens/screens.h"
#include "screens/common.h"
#include "screens/studio.h"
#include "screens/tabs.h"
#include "screens/whos.h"
#include "core/app.h"
#include "core/cavea.h"
#include "core/hit.h"
#include "core/keys.h"
#include "core/store.h"
#include "core/tr.h"
#include "platform/plat.h"
#include "ui/gfx.h"
#include "ui/glass.h"
#include "ui/icon.h"
#include "ui/img.h"
#include "ui/text.h"
#include "stb_image.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define WX 160.0f
#define WY 150.0f
#define CATW 500.0f
#define CATH 64.0f
#define PNX (WX + 560)
#define PNW 1040.0f
#define CLX (PNX + 30)
#define CLW 980.0f
#define CLY (WY + 34)
#define TOP 64.0f /* the panel's heading and the space under it */
#define DEMO_H (CLW * 9 / 16)
#define ROWGAP 4.0f
#define SOURCE "github.com/dimosaur/cavea-star-webos"
#define ABOUT_H 244.0f
#define QR_D 190.0f
#define SET_IN 44.0f /* a setting of the one above it */
#define OUT_RED RGB(0xef, 0x8f, 0x8a)

/* ---- the settings ---- */
typedef struct { const char *v, *lb; } Opt;
static const Opt AUDIO[] = { { "", "Original" }, { "ka", "Georgian" }, { "en", "English" }, { "ru", "Russian" } };
static const Opt SUBS[] = { { "", "Off" }, { "ka", "Georgian" }, { "en", "English" }, { "ru", "Russian" } };
static const Opt COUNT[] = { { "3", NULL }, { "6", NULL }, { "10", NULL }, { "15", NULL } }; /* (NULL: so many seconds) */
static const Opt QUAL[] = { { "", "Auto" }, { "1080", "1080p" }, { "720", "720p" }, { "480", "480p" }, { "360", "360p" } };
static const Opt EARLY[] = { { "0", "Off" }, { "5", NULL }, { "10", NULL }, { "30", NULL } };
#define O(a) a, (int)(sizeof a / sizeof *a)
enum { R_NEXT, R_COUNT, R_EARLY, R_QUALITY, R_AUDIO, R_SUBS, R_EDIT, R_ASK, R_LOG, R_DEVICES, R_KA, R_EN, R_FIXED, R_PROF = 40 /* + a profile; the one after the last: Add */ };
static const struct { const char *name, *desc, *key; const Opt *o; int n; const char *def; } ROW[R_FIXED] = { /* (no choices: a switch) */
  [R_NEXT] = { "Play the next episode by itself", NULL, "autoNext", NULL, 0, "true" },
  [R_COUNT] = { "Countdown before it", NULL, "nextSecs", O(COUNT), "6" },
  [R_EARLY] = { "Start a little earlier", "When going on with something", "resumeBack", O(EARLY), "0" },
  [R_QUALITY] = { "Picture quality", "Auto follows the connection, a chosen one stays", "quality", O(QUAL), "" },
  [R_AUDIO] = { "Audio language", NULL, "playAudio", O(AUDIO), "" },
  [R_SUBS] = { "Subtitles", NULL, "playSubs", O(SUBS), "" },
  [R_EDIT] = { "Edit profiles", "Rename, change the picture or delete" },
  [R_ASK] = { "Ask who's watching at start", NULL, "askProfile", NULL, 0, "true" },
  [R_LOG] = { "Debug log", "For bug reports. Stays on this TV; may show what was played", "debugLog", NULL, 0, "false" },
  [R_DEVICES] = { "Devices", "Where this account is signed in" },
  [R_KA] = { "ქართული" }, [R_EN] = { "English" },
};
enum { C_PLAY, C_HOME, C_PLAYER, C_AUDIO, C_ACCT, C_PROF, C_LANG, C_ABOUT, C_OUT, C_N };
static const struct { const char *name, *icon, *group; } CAT[C_N] = {
  [C_PLAY] = { "Playback", "set_play", "General" }, [C_HOME] = { "Home Studio", "pf_edit" }, [C_PLAYER] = { "Player Studio", "ps_picture" }, [C_AUDIO] = { "Audio and subtitles", "set_aud" },
  [C_ACCT] = { "Account", "set_acct", "Account and app" }, [C_PROF] = { "Profiles", "wn_people" }, [C_LANG] = { "Language", "set_lang" }, [C_ABOUT] = { "About", "info" }, [C_OUT] = { "Sign out", "set_out" },
};
#define MAX_ROWS 12
#define MAX_OPTS 16
#define DEV_VIS 8 /* the devices in view, the rest scrolled to */
#define DEV_H 84.0f
enum { Z_CATS, Z_ROWS, Z_PICK /* a setting's choices, or the devices */ };

typedef struct { Tween fk; float dot; double valAt; int dir; } RowA; /* how focused; the long dot's place; its value changed, from which side */
static struct {
  int zone, cat, row, pick, pickRow /* the row the choices are of */, held /* the press that went into the rows, or back to them: changes nothing yet */;
  int rows[MAX_ROWS], n; float x[MAX_ROWS], y[MAX_ROWS], w[MAX_ROWS], h[MAX_ROWS], tall; RowA a[MAX_ROWS];
  double enterAt, optsAt, pickAt, keysAt, confirmUntil /* Sign out pressed once: a second OK until then signs out */; int optsDir, keysFor, busy;
  Tween cy, cl, rx, ry, rw, rh, rl, py, pl, pn, pk /* the choices in */; Timer1 press;
  CvPlan plan; int planKnown; CvSession *ss; unsigned who /* the account they are of */; int nss, ssFailed, ending /* a device being signed out */; Tween top;
  Nudge nudge;
} S;

static float since(double at) { return (float)(app_now() - at); }
static int is_prof(int r) { return r >= R_PROF; }
static int is_lang(int r) { return r == R_KA || r == R_EN; }
static const char *value_of(int r) { return store_get(ROW[r].key, ROW[r].def); }
static int nopts(int r) { return is_prof(r) ? 0 : ROW[r].n; }
static int is_link(int r) { return r == R_DEVICES || r == R_EDIT; } /* opens something of its own */
static int is_switch(int r) { return r < R_FIXED && !is_lang(r) && !is_link(r) && !nopts(r); }
static int switch_on(int r) { return !strcmp(value_of(r), "true"); }
static const char *opt_label(int r, int i) {
  static char b[MAX_OPTS][24];
  if (ROW[r].o[i].lb) return tr(ROW[r].o[i].lb);
  snprintf(b[i], sizeof b[i], tr("%s s"), ROW[r].o[i].v); return b[i];
}
static int chosen(int r) { /* -1: none of them (a language picked in the player) */
  for (int i = 0; i < nopts(r); i++) if (!strcmp(ROW[r].o[i].v, value_of(r))) return i;
  return -1;
}
static void set(int r, int i) { store_set(ROW[r].key, ROW[r].o[i].v); }
static const char *value_text(int r) {
  static char b[32]; int i = chosen(r);
  if (i < 0 && r == R_QUALITY) { snprintf(b, sizeof b, "%dp", atoi(value_of(r))); return b; } /* one picked in the player */
  return i >= 0 ? opt_label(r, i) : ui_lang_name(value_of(r));
}
static const char *row_name(int r) { return is_lang(r) ? ROW[r].name : tr(ROW[r].name); }
static const char *row_desc(int r) { return r < R_FIXED && ROW[r].desc ? tr(ROW[r].desc) : NULL; }

/* ---- where things are ---- */
static float cat_y(int i) { return 38 + i * (CATH + ROWGAP) + (i >= C_ACCT ? 64 : 0) + (i == C_OUT ? 26 : 0); }
static int studio(void) { return S.cat == C_HOME ? ST_HOME : S.cat == C_PLAYER ? ST_PLAYER : -1; }
static float preview_h(void) { return studio() >= 0 ? DEMO_H : S.cat == C_ABOUT ? ABOUT_H + 24 + QR_D + 18 : S.cat == C_ACCT ? (cavea_signed_in() ? 324 : 60) : S.cat == C_OUT ? (cavea_signed_in() ? 190 : 60) : S.cat == C_PROF && !cavea_signed_in() ? 60 : 0; }
static void build(void) {
  int np; cavea_profiles(&np); S.n = 0;
#define ADD(r) S.rows[S.n++] = (r)
  switch (S.cat) {
  case C_PLAY: ADD(R_NEXT); if (switch_on(R_NEXT)) ADD(R_COUNT); ADD(R_EARLY); ADD(R_QUALITY); break;
  case C_AUDIO: ADD(R_AUDIO); ADD(R_SUBS); break;
  case C_ACCT: if (cavea_signed_in()) ADD(R_DEVICES); break;
  case C_PROF: for (int i = 0; i < np + (np && np < CV_PROFILES_ALLOWED); i++) ADD(R_PROF + i); if (np) ADD(R_EDIT); if (np > 1) ADD(R_ASK); break;
  case C_LANG: ADD(R_KA); ADD(R_EN); break;
  case C_ABOUT: ADD(R_LOG); break;
  }
#undef ADD
  if (S.row >= S.n) S.row = S.n ? S.n - 1 : 0;
  if (S.zone == Z_PICK && S.n && !(S.rows[S.row] == R_DEVICES ? S.nss : nopts(S.rows[S.row]))) S.zone = Z_ROWS;
  if (!S.n && S.zone) S.zone = Z_CATS;
  int cards = 0; for (int i = 0; i < S.n; i++) cards += is_prof(S.rows[i]);
  int per = cards < 4 ? 4 : cards <= 5 ? cards : 4; float cw = (CLW - (per - 1) * 14) / per, y = TOP + preview_h();
  for (int i = 0; i < S.n; i++) {
    int r = S.rows[i];
    if (is_prof(r)) { int c = r - R_PROF; S.x[i] = c % per * (cw + 14); S.y[i] = y + c / per * 254; S.w[i] = cw; S.h[i] = 240; if (i + 1 == cards) y = S.y[i] + 240 + 18; continue; }
    S.x[i] = 0; S.w[i] = CLW; S.y[i] = y; S.h[i] = row_desc(r) ? 96 : 68; y += S.h[i] + ROWGAP;
  }
  S.tall = y - ROWGAP + (S.n ? 0 : 4) + 34 + 30 - 8;
}
static float dot_of(int r) { return is_switch(r) ? (float)switch_on(r) : fmaxf((float)chosen(r), 0); }
static void reset_rows(int from) { for (int i = from; i < MAX_ROWS; i++) { tween_set(&S.a[i].fk, 0); S.a[i].dot = i < S.n ? dot_of(S.rows[i]) : 0; S.a[i].valAt = 0; } }
static void go_cat(int i) {
  if (i == S.cat) return;
  S.optsDir = i > S.cat ? 1 : -1; S.optsAt = app_now(); S.cat = i; S.row = 0; S.confirmUntil = 0; build(); reset_rows(0);
}

/* ---- changing them ---- */
static void changed(int dir) { S.a[S.row].valAt = app_now(); S.a[S.row].dir = dir; }
static void flip(int r) {
  int on = !switch_on(r); store_set(ROW[r].key, on ? "true" : "false");
  if (r == R_LOG) plat_log(on);
  if (r == R_NEXT) { build(); reset_rows(S.row + 1); } /* (its countdown came or went) */
}
static void prof_chosen(int ok, const char *err, void *ud) {
  (void)ud; S.busy = 0;
  char m[256]; snprintf(m, sizeof m, tr("Watching as %s"), cavea_user_name());
  app_toast(ok ? m : tr(err));
}
static void row_ok(void) {
  int r = S.rows[S.row];
  timer_start(&S.press, 0.3f);
  if (is_prof(r)) {
    int n; const CvProfile *p = cavea_profiles(&n); int i = r - R_PROF;
    if (i >= n) { whos_add(); return; }
    if (S.busy || !strcmp(p[i].id, cavea_profile_id())) return;
    S.busy = 1; cavea_choose_profile(p[i].id, prof_chosen, NULL);
  } else if (is_lang(r)) store_set("contentLang", r == R_KA ? "ka" : "en");
  else if (is_switch(r)) flip(r);
  else if (r == R_EDIT) whos_edit();
  else if (r == R_DEVICES) { if (S.nss) { S.zone = Z_PICK; S.pickRow = r; S.pickAt = app_now(); S.pick = 0; S.confirmUntil = 0; tween_set(&S.pl, 0); tween_set(&S.top, 0); } }
  else { S.zone = Z_PICK; S.pickRow = r; S.pickAt = app_now(); S.pick = chosen(r) > 0 ? chosen(r) : 0; tween_set(&S.pl, 0); }
}
static int whose(void) { /* another account, or none: the last one's plan and devices go */
  if (S.who == cavea_account_serial()) return 0;
  S.who = cavea_account_serial(); S.planKnown = 0; free(S.ss); S.ss = NULL; S.nss = S.ssFailed = S.ending = 0; return 1;
}
static int stale(const void *ud) { return (unsigned)(uintptr_t)ud != cavea_account_serial(); }
static int asks_in(void) { return !cavea_signed_in() && (S.cat == C_OUT || S.cat == C_ACCT || S.cat == C_PROF); }
static void cat_ok(void) {
  if (studio() >= 0) { int w = studio(); app_go(SCR_STUDIO, &w); return; }
  if (S.cat != C_OUT && !asks_in()) { if (S.n) { S.zone = Z_ROWS; S.row = S.cat == C_LANG && strcmp(store_get("contentLang", "en"), "ka"); } return; }
  timer_start(&S.press, 0.3f);
  if (asks_in()) { app_go(SCR_LOGIN, NULL); return; }
  if (app_now() >= S.confirmUntil) { S.confirmUntil = app_now() + 4; return; }
  S.confirmUntil = 0; cavea_logout(); whose(); app_toast(tr("Signed out"));
}

static void sessions(CvSession *s, int n, void *ud) {
  if (stale(ud)) { free(s); return; }
  if (!s) { S.ssFailed = 1; return; }
  S.ssFailed = !n; free(S.ss); S.ss = s; S.nss = n;
  if (S.zone == Z_PICK) S.confirmUntil = 0; /* (another device may be under the highlight now) */
}
static int dev_rows(void) { return S.nss + (S.nss > 1); } /* (all the others, last) */
static void dev_ended(int ok, const char *err, void *ud) {
  if (stale(ud)) return;
  S.ending = 0;
  app_toast(tr(ok ? "Signed out there" : err));
  if (ok) cavea_sessions(sessions, ud);
}
static void dev_ok(void) {
  if (S.ending || (S.pick < S.nss && S.ss[S.pick].current)) { nudge_start(&S.nudge, K_RIGHT); return; } /* (this one: Sign out is for that) */
  if (app_now() >= S.confirmUntil) { S.confirmUntil = app_now() + 4; return; }
  S.confirmUntil = 0; S.ending = 1; cavea_session_end(S.pick < S.nss ? S.ss[S.pick].id : NULL, dev_ended, (void *)(uintptr_t)S.who);
}
static void plan(const CvPlan *p, void *ud) { if (stale(ud)) return; S.planKnown = p != NULL; if (p) S.plan = *p; }
static void ask(void) { if (cavea_signed_in()) { cavea_need_user(); void *ud = (void *)(uintptr_t)S.who; cavea_plan(plan, ud); cavea_sessions(sessions, ud); } }
static void enter(const void *params) {
  (void)params;
  S.zone = Z_CATS; S.row = 0; S.confirmUntil = 0; S.enterAt = S.keysAt = app_now(); S.optsAt = 0; S.busy = 0; build(); reset_rows(0);
  tween_set(&S.cy, cat_y(S.cat)); tween_set(&S.cl, 0); tween_set(&S.rl, 0); tween_set(&S.pn, S.tall); tween_set(&S.pk, 0);
  whose(); ask();
}
static int step_row(int d) { /* up or down: past the cards beside it */
  int i = S.row; float y = S.y[i], cx = S.x[i] + S.w[i] / 2; int best = -1; float bd = 1e9f;
  for (int j = 0; j < S.n; j++) { float dy = (S.y[j] - y) * d; if (dy < 1) continue; float q = dy * 4 + fabsf(S.x[j] + S.w[j] / 2 - cx); if (q < bd) { bd = q; best = j; } }
  if (best < 0) return 0;
  S.row = best; return 1;
}
static int key(int k) {
  if (tabs_on()) return tabs_key(k);
  if (!app_key_held()) S.held = 0; else if (S.held && S.zone == Z_ROWS) return 1; /* (the press that came to the rows, still held) */
  if (S.zone == Z_CATS) {
    if (k != K_OK) S.confirmUntil = 0;
    switch (k) {
    case K_UP: if (S.cat) go_cat(S.cat - 1); else tabs_focus(); return 1;
    case K_DOWN: if (S.cat < C_N - 1) go_cat(S.cat + 1); else nudge_start(&S.nudge, k); return 1;
    case K_RIGHT: if (S.cat == C_OUT || !S.n) { nudge_start(&S.nudge, k); return 1; } cat_ok(); S.held = 1; return 1;
    case K_OK: cat_ok(); return 1;
    case K_LEFT: nudge_start(&S.nudge, k); return 1;
    default: return 0;
    }
  }
  int r = S.rows[S.row], n = r == R_DEVICES ? dev_rows() : nopts(r);
  if (S.zone == Z_PICK) {
    if (r == R_DEVICES) { if (k == K_OK) { dev_ok(); return 1; } S.confirmUntil = 0; }
    switch (k) {
    case K_UP: if (S.pick) S.pick--; else nudge_start(&S.nudge, k); return 1;
    case K_DOWN: if (S.pick < n - 1) S.pick++; else nudge_start(&S.nudge, k); return 1;
    case K_OK: set(r, S.pick); S.a[S.row].dot = (float)S.pick; changed(0); S.zone = Z_ROWS; return 1;
    case K_LEFT: case K_BACK: S.zone = Z_ROWS; S.held = 1; return 1;
    default: nudge_start(&S.nudge, k); return 1;
    }
  }
  int d = k == K_RIGHT ? 1 : -1;
  switch (k) {
  case K_UP: case K_DOWN: if (!step_row(k == K_DOWN ? 1 : -1)) nudge_start(&S.nudge, k); return 1;
  case K_LEFT: case K_RIGHT:
    if (is_prof(r)) { int j = S.row + d; if (j >= 0 && j < S.n && S.y[j] == S.y[S.row]) S.row = j; else if (d < 0) S.zone = Z_CATS; else nudge_start(&S.nudge, k); }
    else if (is_lang(r) || is_link(r)) { if (d < 0) S.zone = Z_CATS; else if (is_link(r)) row_ok(); else nudge_start(&S.nudge, k); }
    else if (is_switch(r)) { if (switch_on(r) != (d > 0)) flip(r); else nudge_start(&S.nudge, k); }
    else { int i = chosen(r), to = i < 0 ? 0 : i + d; if (to < 0 || to >= n) nudge_start(&S.nudge, k); else { set(r, to); changed(d); } }
    return 1;
  case K_BACK: S.zone = Z_CATS; return 1;
  case K_OK: row_ok(); return 1;
  default: return 0;
  }
}
static void ptr_cat(int i, int u) { (void)u; tabs_off(); S.zone = Z_CATS; go_cat(i); }
static void ptr_row(int i, int u) { (void)u; if (i < S.n) { tabs_off(); S.confirmUntil = 0; S.zone = Z_ROWS; S.row = i; } }
static void ptr_pick(int i, int u) { (void)u; if (S.pick != i) S.confirmUntil = 0; S.pick = i; }
static void ptr_none(int a, int u) { (void)a; (void)u; }
static void ptr_close(int a, int u) { (void)a; (void)u; S.zone = Z_ROWS; }

static void glide(Tween *t, float v, int at) { if (at) tween_set(t, v); else tween_to(t, v, 0.24f, EASE_SNAP); }
static float pick_h(int n) { return fminf(72, 712.0f / n); }
static void tick(float dt) {
  tabs_tick(dt); if (whose()) ask(); int had = S.n; build(); if (S.n > had) reset_rows(had); /* (signing in or out changes them) */
  if (S.confirmUntil && app_now() >= S.confirmUntil) S.confirmUntil = 0;
  int bar = tabs_on(), in = S.zone != Z_CATS && S.n;
  tween_to(&S.cy, cat_y(S.cat), 0.24f, EASE_SNAP); tween_to(&S.cl, !bar && S.zone == Z_CATS ? 1 : 0, 0.18f, EASE_CSS_EASE);
  if (S.n) { int at = S.rl.v < 0.01f; glide(&S.rx, S.x[S.row], at); glide(&S.ry, S.y[S.row], at); glide(&S.rw, S.w[S.row], at); glide(&S.rh, S.h[S.row], at); }
  tween_to(&S.rl, !bar && in ? 1 : 0, 0.18f, EASE_CSS_EASE);
  int dev = in && S.rows[S.row] == R_DEVICES, np = dev ? dev_rows() : in ? nopts(S.rows[S.row]) : 0; float ph = dev ? DEV_H : np ? pick_h(np) : 0;
  if (dev && S.zone == Z_PICK) {
    if (S.pick >= np) S.pick = np ? np - 1 : 0;
    int top = (int)(S.top.to + 0.5f); if (S.pick < top + 1) top = S.pick - 1; if (S.pick > top + DEV_VIS - 2) top = S.pick - DEV_VIS + 2;
    if (top > np - DEV_VIS) top = np - DEV_VIS;
    tween_to(&S.top, (float)(top < 0 ? 0 : top), 0.24f, EASE_SNAP); tween_tick(&S.top, dt);
  }
  if (S.zone == Z_PICK && np) { glide(&S.py, S.pick * ph, S.pl.v < 0.01f); tween_to(&S.pl, 1, 0.18f, EASE_CSS_EASE); }
  tween_to(&S.pk, S.zone == Z_PICK ? 1 : 0, 0.28f, EASE_SNAP);
  tween_to(&S.pn, S.zone == Z_PICK && np ? 98 + (dev ? fminf(np, DEV_VIS) : np) * ph - 4 + 30 : S.tall, 0.28f, EASE_SNAP);
  Tween *t[] = { &S.cy, &S.cl, &S.rx, &S.ry, &S.rw, &S.rh, &S.rl, &S.py, &S.pl, &S.pn, &S.pk };
  for (int i = 0; i < (int)(sizeof t / sizeof *t); i++) tween_tick(t[i], dt);
  for (int i = 0; i < S.n; i++) {
    tween_to(&S.a[i].fk, !bar && in && i == S.row ? 1 : 0, 0.18f, EASE_CSS_EASE); tween_tick(&S.a[i].fk, dt);
    float to = dot_of(S.rows[i]);
    S.a[i].dot += (to - S.a[i].dot) * fminf(1, dt * 16); if (fabsf(to - S.a[i].dot) < 0.002f) S.a[i].dot = to;
  }
  nudge_tick(&S.nudge, dt); timer_tick(&S.press, dt);
  if (studio() >= 0 && since(S.optsAt) > 0.15f) /* (not while passing by) */ studio_demo_tick(studio(), CLW, DEMO_H, dt); else studio_demo_end();
  int ks = S.zone * 100 + S.cat * 4 + (in && S.n ? is_prof(S.rows[S.row]) + 2 * (is_switch(S.rows[S.row]) || is_lang(S.rows[S.row])) : 0);
  if (ks != S.keysFor) { S.keysFor = ks; S.keysAt = app_now(); }
}

/* ---- drawing ---- */
static void line(const char *s, float x, float cy, int px, int wt, uint32_t c, float w, int al) { text_draw(s, x, cy - text_line_height(px) / 2.0f, px, wt, c, px > 25 ? -0.2f : 0, w, al); }
static void highlight(float x, float y, float w, float h, float lit, uint32_t tint) { /* the side without the focus keeps a soft mark of its place */
  float k = 1 - 0.03f * sinf(timer_x(&S.press) * 3.14159f) * lit;
  if (lit > 0.001f) { gfx_scale_push(k, k, x + w / 2, y + h / 2); if (tint) lglass_tint(x, y, w, h, 16, tint, lit); else lglass_accent(x, y, w, h, 16, lit); gfx_scale_pop(); }
}
static float chip(const char *t, float x, float cy, int lit) { /* its width comes back */
  float w = text_width(t, 20, 700, 0.3f) + 32;
  gfx_rrect(x, cy - 18, w, 36, 18, lit ? acc_a(0.32f) : WHITE_A(14)); gfx_ring(x, cy - 18, w, 36, 18, 1, lit ? acc_a(0.75f) : WHITE_A(30));
  line(t, x + w / 2, cy, 20, 700, lit ? ACC3 | 0xff000000u : WHITE_A(215), 0, ALIGN_CENTER);
  return w;
}
/* the project's page, for a phone: https:// and SOURCE as a QR code, a line of it a number */
static void qr(float x, float y, float d) {
  static const unsigned M[29] = { 0x1fc96e7f, 0x10533541, 0x175f495d, 0x174e745d, 0x1750b05d, 0x105a7a41, 0x1fd5557f, 0x00191c00, 0x1a648276, 0x15161949, 0x0afc979e, 0x0f30b616, 0x1651b9cb, 0x171f5f80, 0x1341c97f,
    0x1f31edca, 0x1ff60922, 0x0e84d5e9, 0x16440cb3, 0x07b269b3, 0x1377d7f4, 0x00139317, 0x1fd74952, 0x1043d51e, 0x174f89f2, 0x17528b7e, 0x1742c71d, 0x105cef92, 0x1fd009fa };
  enum { P = 8, N = 29 * P }; static GLuint t;
  if (!t) { static unsigned char px[N * N]; for (int i = 0; i < N * N; i++) px[i] = M[i / N / P] >> (28 - i % N / P) & 1 ? 255 : 0; t = gfx_tex_create(px, N, N, 1); }
  gfx_rrect(x, y, d, d, 22, WHITE_A(255)); gfx_alpha_tex_uv(t, x + 18, y + 18, d - 36, d - 36, RGB(18, 14, 26), 0, 0, 1, 1);
}
static void preview_about(float x, float y) {
  static GLuint icon; static int asked; const float D = 130, tx = x + 30 + D + 32, tw = CLW - 30 - D - 32 - 30;
  if (!asked) { char p[1100]; int w, h, ch; asked = 1; snprintf(p, sizeof p, "%s/icon.png", plat_asset_dir()); unsigned char *px = stbi_load(p, &w, &h, &ch, 4); if (px) { icon = gfx_tex_create(px, w, h, 4); stbi_image_free(px); } }
  gfx_rrect(x, y, CLW, ABOUT_H, 18, WHITE_A(12)); gfx_ring(x, y, CLW, ABOUT_H, 18, 1, WHITE_A(18));
  gfx_image(icon, x + 30, y + (ABOUT_H - D) / 2, D, D, WHITE_A(255), 0, 0, 1, 1);
  text_draw("Cavea Star", tx, y + 26, 46, 800, WHITE_A(255), -0.8f, tw, ALIGN_LEFT);
  char v[48]; snprintf(v, sizeof v, tr("Version %s"), CAVEA_VERSION); float vw = chip(v, tx, y + 114, 1); chip(tr("Free software under GPL-3.0, built on Stremio Origin"), tx + vw + 12, y + 114, 0);
  text_draw_wrapped(tr("An unofficial cavea.plus app for LG TVs, not made or endorsed by Cavea"), tx, y + 150, tw, 2, 24, 400, WHITE_A(190), 0, ALIGN_LEFT, 33);
  float qy = y + ABOUT_H + 24, w = CLW - 48 - QR_D - 40;
  qr(x + CLW - 24 - QR_D, qy, QR_D);
  text_draw_wrapped(tr("Star the project"), x + 24, qy + 22, w, 1, 30, 700, WHITE_A(255), -0.3f, ALIGN_LEFT, 38);
  text_draw_wrapped(tr("Like the app? Scan the code and give it a star on GitHub"), x + 24, qy + 66, w, 2, 25, 400, WHITE_A(190), 0, ALIGN_LEFT, 34);
  text_draw(SOURCE, x + 24, qy + 140, 24, 600, ACC3 | 0xff000000u, 0, w, ALIGN_LEFT);
}
static const char *caps(const char *s) { /* (Georgian has none: as it is) */
  static char b[96]; size_t i = 0; for (; s[i] && i < sizeof b - 1; i++) b[i] = s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i];
  b[i] = 0; return b;
}
static float figure(const char *v, const char *lb, float right, float cy) { /* a number over its word; its left comes back */
  float w = fmaxf(text_width(v, 46, 800, -0.6f), text_width(lb, 20, 700, 0.6f));
  line(v, right, cy - 14, 46, 800, WHITE_A(255), 0, ALIGN_RIGHT); line(lb, right, cy + 28, 20, 700, WHITE_A(158), 0, ALIGN_RIGHT);
  return right - w;
}
static void preview_acct(float x, float y) {
  if (!cavea_signed_in()) { text_draw_wrapped(tr("Sign in with your cavea.plus account to watch"), x + 24, y + 4, CLW - 48, 2, 28, 400, WHITE_A(199), 0, ALIGN_LEFT, 38); return; }
  const CvProfile *p = prof_now(); const char *em = cavea_user_email(); float cy = y + 84, tx = x + 24 + 132 + 30;
  gfx_shadow(x + 24, cy - 66 + 10, 132, 132, 66, 36, BLACK_A(110)); prof_draw(p, x + 24 + 66, cy, 132, 1);
  float R = x + CLW - 24;
  if (S.cat == C_OUT) { /* (the words in what is left) */
    int n; char b[16]; cavea_profiles(&n); snprintf(b, sizeof b, "%d", S.nss);
    if (S.nss) { R = figure(b, caps(tr("Devices")), R, cy) - 28; gfx_rect(R, cy - 32, 1, 66, WHITE_A(40)); R -= 28; }
    snprintf(b, sizeof b, "%d", n); if (n) R = figure(b, caps(tr("Profiles")), R, cy) - 28;
  }
  text_draw(cavea_user_name(), tx, cy - 66, 40, 800, WHITE_A(255), -0.6f, R - tx, ALIGN_LEFT);
  text_draw(*em ? em : tr("Signed in with your cavea.plus account"), tx, cy - 12, 25, 400, WHITE_A(199), 0, R - tx, ALIGN_LEFT);
  if (S.planKnown) {
    if (S.plan.name[0]) chip(S.plan.name, tx, cy + 50, 1);
  } else chip(tr("cavea.plus account"), tx, cy + 50, 0);
}
static void facts(float x, float y) { /* what the plan gives */
  char b[4][48]; int n; cavea_profiles(&n); const CvPlan *p = &S.plan; const char *lb[4] = { "Picture", "Ads", "Watching at once", "Profiles" };
  snprintf(b[0], 48, "%s", p->quality[0] ? p->quality : "–"); snprintf(b[1], 48, "%s", tr(p->adFree ? "No ads" : "With ads"));
  if (p->devices) snprintf(b[2], 48, "%d", p->devices); else snprintf(b[2], 48, "%s", tr("No limit"));
  snprintf(b[3], 48, tr("%d of %d"), n, p->profiles && p->profiles < CV_PROFILES_ALLOWED ? p->profiles : CV_PROFILES_ALLOWED);
  for (int i = 0; i < 4; i++) {
    float w = (CLW - 3 * 14) / 4, fx = x + i * (w + 14);
    gfx_rrect(fx, y, w, 116, 18, WHITE_A(12)); gfx_ring(fx, y, w, 116, 18, 1, WHITE_A(18));
    const char *s = caps(tr(lb[i])); int px = 20; while (px > 15 && text_width(s, px, 700, 0.3f) > w - 40) px--;
    text_draw(s, fx + 22, y + 18, px, 700, WHITE_A(158), 0.3f, w - 40, ALIGN_LEFT);
    text_draw(S.planKnown ? b[i] : "…", fx + 22, y + 50, 34, 700, WHITE_A(255), -0.4f, w - 40, ALIGN_LEFT);
  }
}

static void draw_value(int r, RowA *a, float R, float cy, float fk) {
  int n = nopts(r), ci = chosen(r); uint32_t on = col_mix(ACC3 | 0xff000000u, ACC_FG, fk), off = col_mix(WHITE_A(56), col_alpha(ACC_FG, 0.3f), fk);
  float e = since(a->valAt), va = e < 0.18f ? ease_apply(EASE_SNAP, e / 0.18f) : 1, vx = R + 16 * a->dir * (1 - va), vy = cy - 8, dy = cy + 13;
  gfx_opacity_push(va);
  line(value_text(r), vx, vy, 26, 600, on, 0, ALIGN_RIGHT);
  gfx_opacity_pop();
  float x = R - (n - 1) * 11 - 16;
  for (int j = 0; j < n; j++) { float k = ci < 0 ? 0 : fmaxf(0, 1 - fabsf(j - a->dot)), w = 6 + 10 * k; gfx_rrect(x, dy, w, 6, 3, col_mix(off, on, k)); x += w + 5; }
}
static void draw_card(int i, float x, float y) { /* a profile, or Add */
  int n; const CvProfile *p = cavea_profiles(&n); int c = S.rows[i] - R_PROF; const CvProfile *q = c < n ? &p[c] : NULL;
  float k = S.a[i].fk.v, w = S.w[i], h = S.h[i], cx = x + w / 2, D = 112, fy = y + 30 + D / 2, s = 1 + 0.035f * k; uint32_t g = prof_color(q);
  gfx_scale_push(s, s, cx, y + h / 2);
  gfx_rrect(x, y, w, h, 26, col_mix(WHITE_A(12), WHITE_A(22), k));
  if (k > 0.01f) { gfx_opacity_push(k); gfx_rrect_v(x, y, w, h, 26, col_alpha(g, 0.42f), col_alpha(g, 0.14f)); gfx_ring(x, y, w, h, 26, 2, col_alpha(col_mix(g, 0xffffffffu, 0.35f), 0.9f)); gfx_opacity_pop(); }
  if (q) {
    if (!strcmp(q->id, cavea_profile_id())) gfx_ring_out(cx - D / 2 - 6, fy - D / 2 - 6, D + 12, D + 12, D / 2 + 6, 3, col_alpha(col_mix(g, 0xffffffffu, 0.35f), 0.95f)); /* (the one in use) */
    gfx_shadow(cx - D / 2, fy - D / 2 + 10, D, D, D / 2, 28, BLACK_A(70)); prof_draw(q, cx, fy, D, 1);
  } else {
    uint32_t col = col_mix(WHITE_A(110), WHITE_A(235), k);
    for (int d = 0; d < 28; d++) { float an = d * 6.2832f / 28; gfx_circle(cx + cosf(an) * (D / 2 - 4), fy + sinf(an) * (D / 2 - 4), 2.6f, col); }
    gfx_rrect(cx - 20, fy - 2.5f, 40, 5, 2.5f, col); gfx_rrect(cx - 2.5f, fy - 20, 5, 40, 2.5f, col);
  }
  text_draw(q ? q->name : tr("Add"), cx, y + 30 + D + 24, 30, k > 0.5f ? 700 : 600, WHITE_A((int)(200 + 55 * k)), 0, w - 28, ALIGN_CENTER);
  gfx_scale_pop();
}
static void draw_row(int i, float X, float Y) {
  int r = S.rows[i], f = S.zone == Z_ROWS && !tabs_on() && i == S.row; RowA *a = &S.a[i]; float x = X + S.x[i], y = Y + S.y[i], h = S.h[i];
  hit_add(x, y, S.w[i], h, ptr_row, i, 0);
  if (f) { x += nudge_x(&S.nudge); y += nudge_y(&S.nudge); }
  if (is_prof(r)) { draw_card(i, x, y); return; }
  float fk = a->fk.v, L = x + 24, R = x + CLW - 24, cy = y + h / 2, rw; const char *d = row_desc(r);
  if (is_lang(r)) { if (!strcmp(store_get("contentLang", "en"), "ka") == (r == R_KA)) icon_draw("check", R - 28, cy - 14, 28, col_mix(ACC3 | 0xff000000u, ACC_FG, fk)); rw = 60; }
  else if (is_link(r)) {
    char v[32] = ""; if (r == R_DEVICES) { if (S.nss) snprintf(v, sizeof v, "%d", S.nss); else snprintf(v, sizeof v, "%s", S.ssFailed ? "–" : "…"); }
    uint32_t c = col_mix(ACC3 | 0xff000000u, ACC_FG, fk); line(v, R - 34, cy, 28, 600, c, 0, ALIGN_RIGHT); icon_draw("k_right", R - 22, cy - 11, 22, c); rw = 110;
  }
  else if (is_switch(r)) { lglass_switch(R - 64, cy - 18, 64, 36, a->dot, a->dot, f); rw = 88; }
  else { draw_value(r, a, R, cy, fk); rw = text_width(value_text(r), 26, 600, -0.2f) + 24; }
  uint32_t lc = col_mix(WHITE_A(255), ACC_FG, fk);
  if (r == R_COUNT) { uint32_t c = col_mix(WHITE_A(90), ACC_FG, fk); gfx_rect(L + 8, cy - 20, 2, 21, c); gfx_rect(L + 8, cy, 22, 2, c); L += SET_IN; rw += SET_IN; }
  if (r == R_AUDIO && !chosen(r)) { const char *t = tr("Each film in its own language"); line(t, R - rw, cy - 8, 22, 400, col_mix(WHITE_A(158), col_alpha(ACC_FG, 0.85f), fk), 0, ALIGN_RIGHT); rw += text_width(t, 22, 400, 0) + 20; }
  line(row_name(r), L, d ? y + 33 : cy, 28, 600, lc, CLW - 48 - rw, ALIGN_LEFT);
  if (d) line(d, L, y + 67, 24, 400, col_mix(WHITE_A(190), col_alpha(ACC_FG, 0.85f), fk), CLW - 48 - rw, ALIGN_LEFT);
}
static void draw_cats(float et) {
  int f0 = S.zone == Z_CATS && !tabs_on(), out = S.cat == C_OUT && cavea_signed_in(); float nx = f0 ? nudge_x(&S.nudge) : 0, ny = f0 ? nudge_y(&S.nudge) : 0;
  if (S.cl.v < 0.999f) gfx_rrect(WX, S.cy.v, CATW, CATH, 16, WHITE_A((int)(24 * (1 - S.cl.v))));
  highlight(WX + nx, S.cy.v + ny, CATW, CATH, S.cl.v, out ? RGB(0xc7, 0x5a, 0x5a) : 0);
  for (int i = 0, st = 0; i < C_N; i++) {
    float y = cat_y(i), e = ease_apply(EASE_SNAP, clampf((et - 0.03f * st++) / 0.3f, 0, 1)), k = i == S.cat ? S.cl.v : 0;
    if (CAT[i].group) { gfx_opacity_push(e); line(tr(CAT[i].group), WX + 20, y - 24 + 10 * (1 - e), 22, 600, WHITE_A(158), CATW - 40, ALIGN_LEFT); gfx_opacity_pop(); e = ease_apply(EASE_SNAP, clampf((et - 0.03f * st++) / 0.3f, 0, 1)); }
    if (i == C_OUT) gfx_rect(WX + 20, y - 15, CATW - 40, 1, WHITE_A((int)(26 * e)));
    hit_add(WX, y, CATW, CATH + ROWGAP, ptr_cat, i, 0);
    int in = i != C_OUT || !cavea_signed_in(); const char *lb = i != C_OUT ? CAT[i].name : in ? "Sign in" : S.confirmUntil && S.zone == Z_CATS ? "Press OK again to sign out" : "Sign out";
    uint32_t tc = in ? col_mix(WHITE_A(i == S.cat ? 255 : 204), ACC_FG, k) : col_mix(OUT_RED, WHITE_A(255), k), ic = in ? col_mix(i == S.cat ? ACC3 | 0xff000000u : WHITE_A(140), ACC_FG, k) : tc;
    float x = WX + (i == S.cat ? nx : 0); y += (i == S.cat ? ny : 0) + 10 * (1 - e);
    gfx_opacity_push(e); icon_draw(i == C_OUT && in ? "set_acct" : CAT[i].icon, x + 20, y + 17, 30, ic); line(tr(lb), x + 70, y + CATH / 2, 27, 600, tc, CATW - 90, ALIGN_LEFT); gfx_opacity_pop();
  }
}
/* "Chrome · Mac" out of a browser's long line about itself */
static void device_name(const char *ua, char *out, size_t cap) {
  static const char *const APP[][2] = { { "CaveaStar", "Cavea Star" }, { "Edg", "Edge" }, { "OPR/", "Opera" }, { "YaBrowser", "Yandex" }, { "SamsungBrowser", "Samsung Internet" }, { "Firefox", "Firefox" }, { "FxiOS", "Firefox" }, { "CriOS", "Chrome" }, { "Chrome", "Chrome" }, { "Safari", "Safari" }, { "okhttp", "Android" }, { "CFNetwork", "iOS" } };
  static const char *const OS[][2] = { { "Web0S", "LG TV" }, { "webOS", "LG TV" }, { "Tizen", "Samsung TV" }, { "iPhone", "iPhone" }, { "iPad", "iPad" }, { "Android TV", "Android TV" }, { "Android", "Android" }, { "Macintosh", "Mac" }, { "Windows", "Windows" }, { "CrOS", "Chromebook" }, { "Linux", "Linux" } };
  const char *a = NULL, *o = NULL;
  for (size_t i = 0; !a && i < sizeof APP / sizeof *APP; i++) if (strstr(ua, APP[i][0])) a = APP[i][1];
  for (size_t i = 0; !o && i < sizeof OS / sizeof *OS; i++) if (strstr(ua, OS[i][0])) o = OS[i][1];
  snprintf(out, cap, "%s%s%s", a ? a : o ? "" : tr("Unknown device"), a && o ? " · " : "", o && (!a || strcmp(a, o)) ? o : "");
}
static void when(long long at, char *out, size_t cap) {
  time_t t = (time_t)at, now = time(NULL), y = now - 86400; struct tm a, b, c; char ck[16]; localtime_r(&t, &a); localtime_r(&now, &b); localtime_r(&y, &c); ui_clock(t, ck, sizeof ck);
  if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) snprintf(out, cap, "%s, %s", tr("Today"), ck);
  else if (a.tm_year == c.tm_year && a.tm_yday == c.tm_yday) snprintf(out, cap, "%s, %s", tr("Yesterday"), ck);
  else snprintf(out, cap, "%02d.%02d.%d, %s", a.tm_mday, a.tm_mon + 1, a.tm_year + 1900, ck);
}
static void draw_devices(float nx, float ny) {
  int n = dev_rows(); float h = DEV_H - 4;
  gfx_clip_push(PNX, WY + 92, PNW, fminf(n, DEV_VIS) * DEV_H + 8); gfx_offset_push(CLX, WY + 98 - S.top.v * DEV_H);
  int own = S.pick < S.nss && S.ss[S.pick].current, sure = S.confirmUntil > 0;
  highlight(nx, S.py.v + ny, CLW, h, S.pl.v, sure ? RGB(0xc7, 0x5a, 0x5a) : 0);
  for (int j = 0; j < n; j++) {
    if (j < S.top.v - 1 || j > S.top.v + DEV_VIS) continue;
    int f = j == S.pick; float e = ease_apply(EASE_SNAP, clampf((since(S.pickAt) - 0.03f * fminf((float)j, 8)) / 0.26f, 0, 1)), x = 24 + (f ? nx : 0) + 18 * (1 - e), y = j * DEV_H + (f ? ny : 0), cy = y + h / 2, rw = 0;
    if (S.zone == Z_PICK) hit_add(0, j * DEV_H, CLW, DEV_H, ptr_pick, j, 0);
    gfx_opacity_push(e);
    uint32_t c = f ? ACC_FG : WHITE_A(255), dc = f ? col_alpha(ACC_FG, 0.85f) : WHITE_A(190); const char *r = NULL;
    if (f && S.ending) ui_spinner(CLW - 44, cy, 13, 1);
    else if (f && !own) r = sure ? tr("Press OK again to sign out") : tr("Sign out");
    if (r) { rw = text_width(r, 24, 600, 0) + 20; line(r, CLW - 24 + nx, cy, 24, 600, c, 0, ALIGN_RIGHT); }
    if (j == S.nss) line(tr("Sign out everywhere else"), x, cy, 28, 600, f ? c : OUT_RED, CLW - 60 - rw, ALIGN_LEFT);
    else {
      const CvSession *s = &S.ss[j]; char nm[96], t[64] = "", d[160]; device_name(s->agent, nm, sizeof nm); if (s->last) when(s->last, t, sizeof t);
      snprintf(d, sizeof d, "%s%s%s", s->profile, s->profile[0] && t[0] ? " · " : "", t);
      if (s->current) { const char *l = tr("This device"); float w = text_width(l, 20, 700, 0.3f) + 32; gfx_rrect(CLW - 24 - w, cy - 18, w, 36, 18, f ? WHITE_A(50) : acc_a(0.32f)); line(l, CLW - 24 - w / 2, cy, 20, 700, f ? ACC_FG : ACC3 | 0xff000000u, 0, ALIGN_CENTER); rw = w + 12; }
      line(nm, x, y + 27, 27, 600, c, CLW - 60 - rw, ALIGN_LEFT); line(d, x, y + 57, 22, 400, dc, CLW - 60 - rw, ALIGN_LEFT);
    }
    gfx_opacity_pop();
  }
  gfx_offset_pop(); gfx_clip_pop();
  if (S.top.v > 0.01f) gfx_rrect_v(PNX + 1, WY + 92, PNW - 2, 44, 0, RGBA(21, 19, 28, 210), RGBA(21, 19, 28, 0));
  if (S.top.v < n - DEV_VIS - 0.01f) gfx_rrect_v(PNX + 1, WY + S.pn.v - 91, PNW - 2, 90, 24, RGBA(21, 19, 28, 0), RGBA(21, 19, 28, 210));
  if (n > DEV_VIS) { float th = DEV_VIS * DEV_H - 24, kh = th * DEV_VIS / n; gfx_rrect(PNX + PNW - 14, WY + 108 + (th - kh) * S.top.v / (n - DEV_VIS), 4, kh, 2, WHITE_A(90)); }
}
static void draw_pick(float a) {
  int r = S.pickRow, n = r == R_DEVICES ? dev_rows() : nopts(r); if (!n) return;
  float p = pick_h(n), h = p - 4; float nx = S.zone == Z_PICK ? nudge_x(&S.nudge) : 0, ny = S.zone == Z_PICK ? nudge_y(&S.nudge) : 0;
  if (S.zone == Z_PICK) { hit_add_act(0, 0, SB_W, SB_H, ptr_none, ptr_close, 0, 0); hit_add_act(PNX, WY, PNW, S.pn.v, ptr_none, ptr_none, 1, 0); }
  gfx_opacity_push(a); gfx_offset_push(56 * (1 - a), 0);
  line(row_name(r), CLX + 24, CLY + 23, 38, 700, WHITE_A(255), CLW - 48, ALIGN_LEFT);
  if (r == R_DEVICES) { draw_devices(nx, ny); gfx_offset_pop(); gfx_opacity_pop(); return; }
  gfx_offset_push(CLX, WY + 98);
  highlight(nx, S.py.v + ny, CLW, h, S.pl.v, 0);
  for (int j = 0; j < n; j++) {
    int f = j == S.pick, on = j == chosen(r); float e = ease_apply(EASE_SNAP, clampf((since(S.pickAt) - 0.03f * fminf((float)j, 8)) / 0.26f, 0, 1)), x = 24 + (f ? nx : 0) + 18 * (1 - e), cy = j * p + h / 2 + (f ? ny : 0);
    if (S.zone == Z_PICK) hit_add(0, j * p, CLW, p, ptr_pick, j, 0);
    gfx_opacity_push(e);
    line(opt_label(r, j), x, cy, 28, on ? 600 : 400, f ? ACC_FG : WHITE_A(on ? 255 : 209), CLW - 150, ALIGN_LEFT);
    if (on) icon_draw("check", CLW - 54 + (f ? nx : 0), cy - 14, 28, f ? ACC_FG : ACC3 | 0xff000000u);
    gfx_opacity_pop();
  }
  gfx_offset_pop(); gfx_offset_pop(); gfx_opacity_pop();
}
static void draw_keys(void) {
  float x = WX + 20, cy = SB_H - 56; uint32_t c = WHITE_A(220); int r = S.zone != Z_CATS && S.n ? S.rows[S.row] : 0;
  gfx_opacity_push(ease_apply(EASE_CSS_EASE, clampf(since(S.keysAt) / 0.2f, 0, 1)));
  if (S.zone == Z_CATS) {
    x += ui_key_hint(x, cy, K_OK, asks_in() ? tr("Sign in") : S.cat != C_OUT ? tr("Open") : tr("Sign out"), c) + 40;
    ui_key_hint(x, cy, K_BACK, tr("Leave settings"), c);
  } else if (S.zone == Z_PICK && r == R_DEVICES) {
    if (S.pick >= S.nss || !S.ss[S.pick].current) x += ui_key_hint(x, cy, K_OK, tr("Sign out"), c) + 40;
    ui_key_hint(x, cy, K_BACK, tr("Go back"), c);
  } else if (S.zone == Z_PICK) { x += ui_key_hint(x, cy, K_OK, tr("Choose"), c) + 40; ui_key_hint(x, cy, K_BACK, tr("Cancel"), c); }
  else {
    if (is_prof(r)) { int n; cavea_profiles(&n); x += ui_key_hint(x, cy, K_OK, r - R_PROF < n ? tr("Choose") : tr("Add profile"), c) + 40; }
    else if (is_lang(r) || is_switch(r) || is_link(r)) x += ui_key_hint(x, cy, K_OK, is_lang(r) ? tr("Choose") : is_link(r) ? tr("Open") : tr("Change"), c) + 40;
    else { x += ui_key_hint(x, cy, K_LEFT, NULL, c) + 8; x += ui_key_hint(x, cy, K_RIGHT, tr("Change"), c) + 40; x += ui_key_hint(x, cy, K_OK, tr("All choices"), c) + 40; }
    ui_key_hint(x, cy, K_BACK, tr("Go to the categories"), c);
  }
  gfx_opacity_pop();
}
static void draw(void) {
  float et = since(S.enterAt), fa = ease_apply(EASE_CSS_EASE, clampf(et / 0.42f, 0, 1)), a = S.pk.v;
  ui_glows(1);
  tabs_draw();
  tabs_page_push(); gfx_opacity_push(fa); gfx_offset_push(0, 22 * (1 - fa));
  gfx_offset_push(0, WY); draw_cats(et); gfx_offset_pop();
  gfx_rrect(PNX, WY, PNW, S.pn.v, 24, RGBA(21, 19, 28, 150)); gfx_rrect_v(PNX, WY, PNW, S.pn.v, 24, WHITE_A(10), WHITE_A(0)); gfx_ring(PNX, WY, PNW, S.pn.v, 24, 1, WHITE_A(22));
  if (a < 0.999f) {
    float oe = ease_apply(EASE_SNAP, clampf(since(S.optsAt) / 0.24f, 0, 1));
    gfx_clip_push(PNX, WY, PNW, S.pn.v); gfx_opacity_push((1 - a) * oe); gfx_offset_push(-56 * a, 14 * S.optsDir * (1 - oe)); /* (in from the side the focus moved to) */
    line(tr(S.cat == C_OUT && !cavea_signed_in() ? "Sign in" : CAT[S.cat].name), CLX + 24, CLY + 23, 38, 700, WHITE_A(255), CLW - 48, ALIGN_LEFT);
    float y = CLY + TOP;
    if (studio() >= 0) { studio_demo_draw(CLX, y, CLW, DEMO_H, 18); hit_add(CLX, y, CLW, DEMO_H, ptr_cat, S.cat, 1); } else if (S.cat == C_ABOUT) preview_about(CLX, y); else if (S.cat == C_OUT || S.cat == C_ACCT || asks_in()) preview_acct(CLX, y);
    if (S.n && !is_prof(S.rows[S.row])) highlight(CLX + S.rx.v + (S.zone == Z_ROWS ? nudge_x(&S.nudge) : 0), CLY + S.ry.v + (S.zone == Z_ROWS ? nudge_y(&S.nudge) : 0), S.rw.v, S.rh.v, S.rl.v, 0);
    if (S.cat == C_ACCT && cavea_signed_in()) facts(CLX, y + 180);
    for (int i = 0; i < S.n; i++) draw_row(i, CLX, CLY);
    gfx_offset_pop(); gfx_opacity_pop(); gfx_clip_pop();
  }
  if (a > 0.001f && S.n) draw_pick(a);
  draw_keys();
  gfx_offset_pop(); gfx_opacity_pop(); tabs_page_pop();
  tabs_draw_over();
}

static void leave(void) { studio_demo_end(); }
static Screen Sc = { .enter = enter, .leave = leave, .key = key, .tick = tick, .draw = draw };
Screen *settings_screen(void) { return &Sc; }
