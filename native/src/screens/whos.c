/* SPDX-License-Identifier: GPL-3.0-only */
#include "screens/whos.h"
#include "screens/common.h"
#include "screens/screens.h"
#include "screens/tabs.h"
#include "core/hit.h"
#include "core/keys.h"
#include "core/store.h"
#include "core/tr.h"
#include "ui/gfx.h"
#include "ui/glass.h"
#include "ui/icon.h"
#include "ui/img.h"
#include "ui/kb.h"
#include "ui/text.h"
#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROW_Y 540.0f
#define TILES (CV_MAX_PROFILES + 1)
#define NAME_CAP sizeof ((CvProfile *)0)->name
#define NAME_TYPED 64 /* a longer one, from the website, is kept but not added to */
/* the form: a new profile, or one changed */
#define FX 540.0f /* the left half's middle */
#define PIC_Y 640.0f
#define PIC_D 92.0f
#define PIC_STEP 116.0f
#define GO_Y 750.0f
#define DEL_Y 846.0f
#define SURE_SECS 4 /* a second OK until then deletes */
#define KB_X 1010.0f
#define KB_Y 210.0f

static struct {
  int sel, busy /* cavea.plus asked */; double openAt, since /* the list waited for */;
  Spring grow[TILES]; uint32_t glow; Nudge nudge;
  int adding /* the form is open */, direct /* opened to add one: Back leaves */, zone /* 0 the keyboard, 1 the pictures, 2 Add or Save, 3 Delete */, pic /* -1: one of its own */;
  int editing /* the row chooses the one to change */; CvProfile of /* the one in the form, its id "" a new one */; double sureUntil;
  char name[NAME_CAP]; Kb kb; Spring pics[CV_AVATARS]; Tween in;
} W;

/* ---- the pictures ---- */
const CvProfile *prof_now(void) {
  int n; const CvProfile *p = cavea_profiles(&n);
  for (int i = 0; i < n; i++) if (!strcmp(p[i].id, cavea_profile_id())) return &p[i];
  return NULL;
}
static uint32_t avatar_color(const char *url) { /* the website's own five */
  static const uint32_t C[CV_AVATARS] = { RGB(136, 24, 204), RGB(64, 40, 220), RGB(70, 205, 226), RGB(10, 178, 132), RGB(226, 48, 190) };
  const char *a = strstr(url, "/avatars/avatar-"); int i = a ? atoi(a + 16) : 0;
  return i >= 1 && i <= CV_AVATARS ? C[i - 1] : ACC | 0xff000000u;
}
uint32_t prof_color(const CvProfile *p) { return p ? avatar_color(p->avatar) : ACC | 0xff000000u; }
static void pic_draw(const char *url, const char *name, float cx, float cy, float d, float alpha) { /* decoded at the sizes of the bar, of the cards, of the page */
  int s = d > 130 ? 300 : d > 60 ? 112 : 48; GLuint t = *url ? img_get_shaped(url, s, s, s / 2.0f, 1) : 0;
  gfx_opacity_push(alpha);
  if (t) {
    gfx_image(t, cx - d / 2, cy - d / 2, d, d, WHITE_A(255), 0, 0, 1, 1);
    int live = gfx_live_shapes(1); gfx_ring(cx - d / 2, cy - d / 2, d, d, d / 2, 1.5f, WHITE_A(50)); gfx_live_shapes(live); /* (a dark one, over the dark) */
  } else { /* not here (yet): its colour and the name's first letter */
    uint32_t c = avatar_color(url); char l[5] = ""; int n = 0, live = gfx_live_shapes(1);
    gfx_rrect_v(cx - d / 2, cy - d / 2, d, d, d / 2, col_mix(c, 0xffffffffu, 0.2f), col_mix(c, 0xff000000u, 0.25f)); gfx_live_shapes(live);
    for (const char *p = name; *p && n < 4 && (!n || (*p & 0xc0) == 0x80); p++) l[n++] = *p;
    int px = (int)(s * 0.42f); float k = d * 0.42f / px;
    gfx_scale_push(k, k, cx, cy); text_draw(l, cx, cy - text_line_height(px) / 2.0f, px, 700, WHITE_A(255), 0, 0, ALIGN_CENTER); gfx_scale_pop();
  }
  gfx_opacity_pop();
}
void prof_draw(const CvProfile *p, float cx, float cy, float d, float alpha) { if (p) pic_draw(p->avatar, p->name, cx, cy, d, alpha); }

/* ---- when it shows ---- */
static int whos_asks(void) { return strcmp(store_get("askProfile", "true"), "false") != 0; }
static int count(void) { int n; cavea_profiles(&n); return n; }
static int tiles(void) { int n = count(); return n && n < CV_PROFILES_ALLOWED && !W.editing ? n + 1 : n; } /* (Add last) */
static int asked; /* since the start */
static void show(int adding) {
  asked = 1; W.busy = W.editing = 0; W.openAt = W.since = app_now(); W.glow = prof_color(prof_now()); W.sel = 0;
  int n; const CvProfile *p = cavea_profiles(&n);
  for (int i = 0; i < n; i++) if (!strcmp(p[i].id, cavea_profile_id())) W.sel = i;
  for (int i = 0; i < TILES; i++) W.grow[i] = (Spring){ 1, 0 };
  W.adding = W.direct = adding; tween_set(&W.in, (float)adding);
}
static void form_open(const CvProfile *of) { /* NULL: a new one */
  W.adding = 1; W.zone = 0; W.pic = 0; W.sureUntil = 0;
  memset(&W.of, 0, sizeof W.of); if (of) W.of = *of;
  snprintf(W.name, sizeof W.name, "%s", W.of.name);
  int n; const CvProfile *p = cavea_profiles(&n);
  if (of) { int i = !strncmp(of->key, "avatar-", 7) ? atoi(of->key + 7) : 0; W.pic = i >= 1 && i <= CV_AVATARS ? i - 1 : -1; }
  else for (int i = 0; i < n; i++) { char end[16]; snprintf(end, sizeof end, "avatar-%d.", W.pic + 1); if (strstr(p[i].avatar, end) && W.pic < CV_AVATARS - 1) { W.pic++; i = -1; } } /* (a picture nobody has yet) */
  W.kb = (Kb){ .ka = !strcmp(store_get("contentLang", "en"), "ka"), .caps = !of };
  for (int i = 0; i < CV_AVATARS; i++) W.pics[i] = (Spring){ 1, 0 };
  tween_to(&W.in, 1, 0.36f, EASE_WEB);
#ifdef SB_MAC
  SDL_StartTextInput(); /* (the Mac's keyboard types too) */
#endif
}
static void form_close(void) {
  W.adding = 0; tween_to(&W.in, 0, 0.3f, EASE_WEB);
#ifdef SB_MAC
  SDL_StopTextInput();
#endif
}
void whos_open(void) { show(0); app_go(SCR_WHO, NULL); }
void whos_add(void) { show(1); form_open(NULL); app_go(SCR_WHO, NULL); }
void whos_edit(void) { show(0); W.editing = 1; app_go(SCR_WHO, NULL); }
void whos_start(void) { if (cavea_signed_in() && whos_asks() && atoi(store_get("profiles", "0")) > 1) whos_open(); } /* (as many as the last time: known for sure in a moment) */
void whos_known(int ok) {
  int n = count();
  if (ok) { char b[8]; snprintf(b, sizeof b, "%d", n); store_set("profiles", b); }
  if (app_screen() == SCR_WHO) { if (n < 2) app_back(); else show(0); return; } /* (no answer, or one profile only: nothing to ask) */
  if (ok && n > 1 && !asked && whos_asks() && app_screen() < SCR_TITLE) whos_open();
}
static void leave(void) { if (W.adding) form_close(); }

/* ---- the row ---- */
static float pitch(void) { int n = tiles(); return fminf(290, 1700.0f / (n ? n : 1)); }
static float tile_d(void) { return pitch() * 0.72f; }
static float tile_x(int i) { return SB_W / 2 + (i - (tiles() - 1) / 2.0f) * pitch(); }
static void go(void) { tabs_fly(tile_x(W.sel), ROW_Y, tile_d() * 1.15f); app_back(); } /* (the picture goes to its place in the bar) */
static void chosen(int ok, const char *err, void *ud) {
  (void)ud; W.busy = 0;
  if (!ok) app_toast(tr(err)); else if (app_screen() == SCR_WHO) go();
}
static void row_ok(void) {
  int n; const CvProfile *p = cavea_profiles(&n);
  if (W.editing) { if (W.sel < n) form_open(&p[W.sel]); return; }
  if (W.sel >= n) { form_open(NULL); return; }
  if (!strcmp(p[W.sel].id, cavea_profile_id())) { go(); return; }
  W.busy = 1; cavea_choose_profile(p[W.sel].id, chosen, NULL);
}

/* ---- the form ---- */
static int deletable(void) { return W.of.id[0] && strcmp(W.of.id, cavea_profile_id()); } /* (not the one watching: another is chosen first) */
static void changed(int ok, const char *err, void *ud) { /* ud: it was deleted */
  W.busy = 0;
  if (!ok) { app_toast(tr(err)); return; }
  char b[8]; snprintf(b, sizeof b, "%d", count()); store_set("profiles", b);
  app_toast(tr(!W.of.id[0] ? "Profile added" : ud ? "Profile deleted" : "Profile saved"));
  if (app_screen() != SCR_WHO) return;
  if (W.direct) { app_back(); return; }
  form_close(); if (!W.of.id[0] || W.sel >= count()) W.sel = count() - 1;
}
static void save(void) {
  size_t n = strlen(W.name); while (n && W.name[n - 1] == ' ') W.name[--n] = 0;
  if (!n) { W.zone = 0; app_toast(tr("Type a name first")); return; }
  W.busy = 1;
  if (W.of.id[0]) cavea_edit_profile(W.of.id, W.name, W.pic + 1, changed, NULL); else cavea_add_profile(W.name, W.pic + 1, changed, NULL);
}
static void delete(void) {
  if (app_now() >= W.sureUntil) { W.sureUntil = app_now() + SURE_SECS; return; }
  W.sureUntil = 0; W.busy = 2; cavea_delete_profile(W.of.id, changed, &W);
}
static int form_key(int k) {
  if (k != K_OK) W.sureUntil = 0;
  if (k == K_BACK) { if (W.direct) return 0; form_close(); return 1; }
  if (k == K_DEL) { kb_erase(W.name); return 1; }
  if (W.zone == 0) {
    if (kb_key(&W.kb, k, W.name, NAME_TYPED) != KB_EDGE) return 1;
    if (k == K_LEFT) W.zone = W.kb.r < 5 ? 1 : 2; else nudge_start(&W.nudge, k);
    return 1;
  }
  switch (k) {
  case K_LEFT: if (W.zone == 1 && W.pic > 0) W.pic--; else nudge_start(&W.nudge, k); return 1;
  case K_RIGHT: if (W.zone == 1 && W.pic < CV_AVATARS - 1) W.pic++; else W.zone = 0; return 1;
  case K_UP: if (W.zone > 1) W.zone--; else nudge_start(&W.nudge, k); return 1;
  case K_DOWN: if (W.zone == 1 || (W.zone == 2 && deletable())) W.zone++; else nudge_start(&W.nudge, k); return 1;
  case K_OK: if (W.zone == 1) W.zone = 2; else if (W.zone == 3) delete(); else save(); return 1;
  default: return 1;
  }
}
static void text(const char *u) { if (W.adding && !W.busy && (unsigned char)*u >= 32 && *u != 127) { W.zone = 0; kb_type(W.name, NAME_TYPED, u); } }

static int key(int k) {
  if (W.busy) return 1;
  if (W.adding) return form_key(k);
  if (!count()) return k != K_BACK;
  switch (k) {
  case K_LEFT: if (W.sel) W.sel--; else nudge_start(&W.nudge, k); return 1;
  case K_RIGHT: if (W.sel < tiles() - 1) W.sel++; else nudge_start(&W.nudge, k); return 1;
  case K_UP: case K_DOWN: nudge_start(&W.nudge, k); return 1;
  case K_OK: row_ok(); return 1;
  default: return 0; /* (Back: as the profile in use) */
  }
}
static void ptr_tile(int i, int u) { (void)u; if (!W.busy) W.sel = i; }
static void ptr_key(int r, int c) { if (W.busy) return; W.zone = 0; W.kb.r = r; W.kb.c = c; }
static void ptr_pic(int i, int u) { (void)u; if (!W.busy) { W.zone = 1; W.pic = i; } }
static void ptr_go(int zone, int u) { (void)u; if (W.busy) return; if (W.zone != zone) W.sureUntil = 0; W.zone = zone; }

static void form_pic(char *url, size_t cap) { /* the picture chosen */
  char av[16]; snprintf(av, sizeof av, "avatar-%d", W.pic + 1);
  if (W.pic < 0) snprintf(url, cap, "%s", W.of.avatar); else cavea_avatar_url(av, url, cap);
}
static void tick(float dt) {
  nudge_tick(&W.nudge, dt); tween_tick(&W.in, dt); kb_tick(&W.kb, dt);
  int n; const CvProfile *p = cavea_profiles(&n);
  if (!n && app_now() - W.since > 12) { app_back(); return; }
  for (int i = 0; i < TILES; i++) spring_step(&W.grow[i], i == W.sel && !W.adding ? 1.16f : 1, dt);
  for (int i = 0; i < CV_AVATARS; i++) spring_step(&W.pics[i], W.adding && i == W.pic ? 1.14f : 1, dt);
  if (W.sureUntil && app_now() >= W.sureUntil) W.sureUntil = 0;
  char url[sizeof ((CvProfile *)0)->avatar]; form_pic(url, sizeof url);
  uint32_t c = W.adding ? avatar_color(url) : W.sel < n ? prof_color(&p[W.sel]) : ACC | 0xff000000u;
  W.glow = col_mix(W.glow, c, fminf(1, dt * 5)); /* the page's light takes the picture's colour */
}

static float stag(int i, float delay) { return ease_apply(EASE_OUT, clampf((float)((app_now() - W.openAt - delay - 0.05 * i) / 0.32), 0, 1)); }
static void ring(float cx, float cy, float d, float gap, float t, float k) { gfx_ring_out(cx - d / 2 - gap, cy - d / 2 - gap, d + 2 * gap, d + 2 * gap, d / 2 + gap, t, WHITE_A((int)(255 * k))); }
static void draw_row(void) {
  int n, all = tiles(); const CvProfile *p = cavea_profiles(&n);
  text_draw(tr(W.editing ? "Edit profiles" : "Who's watching?"), SB_W / 2, 262, 64, 800, WHITE_A(255), -0.5f, 0, ALIGN_CENTER);
  if (!n) { ui_spinner(SB_W / 2, ROW_Y, 34, 1); return; }
  for (int i = 0; i < all; i++) {
    int f = i == W.sel; float e = stag(i, 0.05f), d = tile_d() * W.grow[i].s, k = clampf((W.grow[i].s - 1) / 0.16f, 0, 1);
    float cx = tile_x(i) + (f ? nudge_x(&W.nudge) : 0), cy = ROW_Y + 18 * (1 - e) + (f ? nudge_y(&W.nudge) : 0), y = ROW_Y + tile_d() * 0.58f + 28;
    if (f && W.busy) d *= 1 + 0.03f * sinf((float)fmod(app_now(), 100) * 7);
    gfx_opacity_push(e * (W.busy && !f ? 0.35f : 1));
    int live = gfx_live_shapes(1);
    if (i < n) gfx_shadow(cx - d / 2, cy - d / 2 + 14, d, d, d / 2, 40, BLACK_A(90));
    else { gfx_circle(cx, cy, d / 2, WHITE_A((int)(16 + 22 * k))); gfx_ring(cx - d / 2, cy - d / 2, d, d, d / 2, 2, WHITE_A((int)(50 + 40 * k))); }
    if (k > 0.01f) ring(cx, cy, d, 8, 4, k);
    gfx_live_shapes(live);
    if (i < n) { prof_draw(&p[i], cx, cy, d, 1); img_get_shaped(p[i].avatar, 112, 112, 56, 1); img_get_shaped(p[i].avatar, 48, 48, 24, 1); } /* (the sizes it flies to the bar in, ready) */
    if (i < n && W.editing) { float r = d * 0.36f; gfx_circle(cx + r, cy + r, 27, RGBA(30, 26, 42, 255)); icon_draw("pf_edit", cx + r - 14, cy + r - 14, 28, WHITE_A(255)); }
    if (i >= n) { uint32_t c = WHITE_A((int)(160 + 95 * k)); gfx_rrect(cx - 24, cy - 3, 48, 6, 3, c); gfx_rrect(cx - 3, cy - 24, 6, 48, 3, c); }
    text_draw(i < n ? p[i].name : tr("Add"), cx, y, 34, k > 0.5f ? 700 : 500, WHITE_A((int)(150 + 105 * k)), 0, pitch() - 16, ALIGN_CENTER);
    hit_add(tile_x(i) - pitch() / 2, ROW_Y - tile_d() / 2 - 20, pitch(), tile_d() + 110, ptr_tile, i, 0);
    gfx_opacity_pop();
  }
}
static void draw_form(void) {
  float nx = nudge_x(&W.nudge), ny = nudge_y(&W.nudge); char url[sizeof ((CvProfile *)0)->avatar], av[16];
  text_draw(tr(W.of.id[0] ? "Edit profile" : "New profile"), FX, 210, 56, 800, WHITE_A(255), -0.5f, 700, ALIGN_CENTER);
  form_pic(url, sizeof url);
  gfx_shadow(FX - 110, 318 + 14, 220, 220, 110, 40, BLACK_A(90)); pic_draw(url, W.name, FX, 428, 220, 1);
  for (int i = 0; i < CV_AVATARS; i++) {
    int f = W.zone == 1 && i == W.pic; float x = FX + (i - (CV_AVATARS - 1) / 2.0f) * PIC_STEP, y = PIC_Y, d = PIC_D * W.pics[i].s;
    hit_add(x - PIC_STEP / 2, y - PIC_D / 2 - 10, PIC_STEP, PIC_D + 20, ptr_pic, i, 0);
    if (f) { x += nx; y += ny; }
    snprintf(av, sizeof av, "avatar-%d", i + 1); cavea_avatar_url(av, url, sizeof url);
    pic_draw(url, "", x, y, d, i == W.pic ? 1 : 0.75f);
    int live = gfx_live_shapes(1); if (i == W.pic) ring(x, y, d, 5, f ? 4 : 2.5f, f ? 1 : 0.55f); gfx_live_shapes(live);
  }
  int old = W.of.id[0] != 0, f = W.zone == 2;
  const char *l = tr(W.busy == 2 ? "Removing…" : W.busy ? old ? "Saving…" : "Adding…" : old ? "Save" : "Add profile"); float w = ui_button_w(l, NULL);
  ui_button(l, NULL, FX - w / 2 + (f ? nx : 0), GO_Y + (f ? ny : 0), 76, f);
  if (W.busy) ui_spinner(FX + w / 2 + 46, GO_Y + 38, 16, 1);
  hit_add(FX - w / 2, GO_Y, w, 76, ptr_go, 2, 0);
  if (deletable()) {
    f = W.zone == 3; l = tr(W.sureUntil ? "Press OK again to delete it for good" : "Delete profile"); w = ui_button_w(l, NULL);
    ui_button(l, NULL, FX - w / 2 + (f ? nx : 0), DEL_Y + (f ? ny : 0), 64, f);
    hit_add(FX - w / 2, DEL_Y, w, 64, ptr_go, 3, 0);
  } else if (old && count() > 1) text_draw_wrapped(tr("To delete this profile, switch to another one first"), FX, DEL_Y + 8, 700, 2, 24, 400, WHITE_A(170), 0, ALIGN_CENTER, 33);
  kb_draw(&W.kb, W.name, tr("Name"), NULL, KB_X, KB_Y, W.zone == 0, W.zone == 0 ? nx : 0, W.zone == 0 ? ny : 0, ptr_key);
}
static void draw(void) {
  ui_glows_col(1.15f, W.glow);
  float a = W.in.v;
  if (a < 0.999f && !W.direct) { gfx_opacity_push(1 - a); draw_row(); gfx_opacity_pop(); }
  if (W.adding) hit_begin(); /* (only the form is there to point at) */
  if (a > 0.001f) { gfx_opacity_push(a); gfx_offset_push(0, 24 * (1 - a)); draw_form(); gfx_offset_pop(); gfx_opacity_pop(); }
}
static Screen Sc = { .leave = leave, .key = key, .text = text, .tick = tick, .draw = draw };
Screen *whos_screen(void) { return &Sc; }
