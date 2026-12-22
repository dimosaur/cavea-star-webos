/* SPDX-License-Identifier: GPL-3.0-only */
/* The studios (see studio.h). What is behind the glass, Home or the film's still, is drawn into a picture of its own and
   again only when it changes; a small soft copy of it is what the glass bends. */
#include "screens/studio.h"
#include "screens/common.h"
#include "screens/screens.h"
#include "screens/substyle.h"
#include "core/app.h"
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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define RAIL_X 1776.0f
#define RAIL_W 96.0f
#define RAIL_CY 576.0f
#define STOP_H 92.0f
#define CARD_X 1316.0f
#define CARD_W 440.0f
#define IN 30.0f
#define W 380.0f /* the card's words */
#define LH 30.0f
#define SOFT_W 240
#define SOFT_H 135

/* ---- what is set ---- */
typedef struct { const char *v, *lb; } Opt;
static const Opt SIZE[] = { { "small", "Small" }, { "medium", "Medium" }, { "large", "Large" } };
static const Opt CONT[] = { { "play", "Plays at once" }, { "page", "Opens its page" } };
static const Opt CLOCK[] = { { "24", "24-hour" }, { "12", "12-hour" } };
static const Opt STEP[] = { { "5", NULL }, { "10", NULL }, { "15", NULL }, { "20", NULL }, { "30", NULL } }; /* (so many seconds) */
static const Opt SKIP[] = { { "show", "Show the button" }, { "auto", "Skip by itself" }, { "off", "Off" } };
#define O(a) a, (int)(sizeof a / sizeof *a)
enum { Q_ACCENT, Q_SIZE, Q_LEFT, Q_CONT, Q_CLOCK, Q_STEP, Q_ENDS, Q_SKIP, Q_SUB /* + SUB_SIZE.. SUB_POS */ };
static const struct { const char *key, *def; const Opt *o; int n; } Q[Q_SUB] = { /* (no choices: a switch) */
  [Q_ACCENT] = { "accent", "cavea" }, [Q_SIZE] = { "posterSize", "medium", O(SIZE) }, [Q_LEFT] = { "contLeft", "true" }, [Q_CONT] = { "contOpen", "play", O(CONT) },
  [Q_CLOCK] = { "clockFormat", "24", O(CLOCK) }, [Q_STEP] = { "seekStep", "10", O(STEP) }, [Q_ENDS] = { "endsAt", "true" }, [Q_SKIP] = { "skipIntro", "show", O(SKIP) },
};
static const char *q_key(int q) { return q >= Q_SUB ? substyle_key_of(q - Q_SUB) : Q[q].key; }
static const char *q_opt(int q, int i) { return q >= Q_SUB ? substyle_opt(q - Q_SUB, i) : q == Q_ACCENT ? ACCENTS[i].key : Q[q].o[i].v; }
static const char *q_kept(int q) { return store_kept(q_key(q), q < Q_SUB ? Q[q].def : substyle_opt(q - Q_SUB, 0)); }
static int switch_on(int q) { return strcmp(store_get(Q[q].key, Q[q].def), "false") != 0; }

#define MAXSTOP 5
static const struct { const char *name, *icon; } STOP[2][MAXSTOP] = {
  { { "Colour", "st_colour" }, { "Posters", "st_layout" }, { "Continue Watching", "set_play" }, { "Clock", "st_clock" }, { "Done", "check" } },
  { { "Subtitles", "ps_subs" }, { "Seek bar", "ps_seek" }, { "Skip intro", "ps_skip" }, { "Done", "check" } },
};
enum { H_COLOUR, H_POSTERS, H_CONT, H_CLOCK };
enum { P_SUBS, P_SEEK, P_SKIP };
static const int NSTOP[2] = { 5, 4 };
#define ALL_KEPT "Everything you picked is already in use"

/* ---- a card ---- */
enum { I_OPT, I_SWITCH, I_STEP, I_CHIP, I_DOT /* a colour */, I_ROW /* its colours stand on it */, I_HEAD };
typedef struct { int kind, q, i, nl, stack /* its words over its control */; float x, y, w, h, room /* its words' */, vw /* a stepper's value's */; const char *lb; } Item;
typedef struct { int stop, n; float h; Item it[24]; } Card;
static struct {
  int which, demo, on, stop, in /* the focus in the card */, sel, dir; double at, stepAt, sceneAt[MAXSTOP]; float round /* the picture's corners, in Settings */; int stepped, stepDir, held /* the press that went into the card: not a step yet */;
  Card c, old; Tween ry, cy, ch, cf, inK, fx, fy, fw, fh, fr, ff, rk, scene[MAXSTOP], sw; Nudge nudge;
  GfxTarget page, soft[2]; int broken; char seen[512]; double drawnAt, seenAt; int again;
} T;

static int done(void) { return T.stop == NSTOP[T.which] - 1; }
static int focusable(const Item *t) { return t->kind < I_ROW; }
static int is_choice(const Item *t) { return t->kind == I_OPT || t->kind == I_CHIP || t->kind == I_DOT; }
static int is_kept(const Item *t) { return is_choice(t) && !strcmp(q_opt(t->q, t->i), q_kept(t->q)); }
static const char *item_label(const Item *t, char *b, size_t cap) {
  if (t->lb) return tr(t->lb);
  snprintf(b, cap, tr("%s s"), Q[t->q].o[t->i].v); return b;
}
static Item *add(Card *c, int kind, int q, int i, float x, float y, float w, float h, const char *lb) {
  Item *t = &c->it[c->n++]; *t = (Item){ .kind = kind, .q = q, .i = i, .nl = 1, .x = x, .y = y, .w = w, .h = h, .lb = lb }; return t;
}
static float ctrl_y(const Item *t) { return t->y + (t->stack ? t->h - 32 : t->h / 2); }
static float row(Card *c, int kind, int q, int i, float y, float ctrl, const char *lb) { /* the next one's y */
  Item *t = add(c, kind, q, i, 0, y, W, 64, lb); const char *s = tr(lb); t->room = W - 56 - ctrl; t->vw = ctrl - 2 * 38 - 16;
  if (text_width(s, 26, 500, 0) > t->room) {
    if (kind != I_STEP && kind != I_ROW && strchr(s, ' ')) { t->nl = 2; t->h = 94; }
    else { t->stack = 1; t->h = 14 + LH + 64; t->room = W - 56; t->vw = W - 56 - 2 * 38; }
  }
  return y + t->h + 12;
}
static float opts(Card *c, int q, float y) { for (int i = 0; i < Q[q].n; i++) y = row(c, I_OPT, q, i, y, 44, Q[q].o[i].lb); return y; }
static float head(Card *c, float y, const char *lb) { Item *t = add(c, I_HEAD, 0, 0, 0, y + 8, W, LH, lb); t->nl = text_wrap_count(tr(lb), W, 2, 24, 500, 0); t->h = t->nl * LH; return y + 8 + t->h + 10; }
static float dots(Card *c, int k, float y) {
  int n = substyle_nopts(k); float x = W - 28 - n * 44 - (n - 1) * 16; y = row(c, I_ROW, Q_SUB + k, 0, y, W - x, substyle_name(k));
  float cy = ctrl_y(&c->it[c->n - 1]);
  for (int i = 0; i < n; i++) add(c, I_DOT, Q_SUB + k, i, x + i * 60, cy - 22, 44, 44, NULL);
  return y;
}
static float steps(Card *c, int k, float y) { return row(c, I_STEP, Q_SUB + k, 0, y, clampf(substyle_text_w(k, 26), 56, 196) + 2 * 38 + 16, substyle_name(k)); }
static void build(Card *c, int which, int stop) {
  float y = 92; c->n = 0; c->stop = stop;
  if (stop == NSTOP[which] - 1) { c->h = y + text_wrap_count(tr(ALL_KEPT), W, 5, 24, 400, 0) * 32 + 30; return; }
  if (which == ST_HOME) switch (stop) {
  case H_COLOUR:
    for (int i = 0; i < NACCENTS; i++) add(c, I_DOT, Q_ACCENT, i, i % 5 * 81.0f, y + i / 5 * 78, 56, 56, NULL);
    y += (NACCENTS + 4) / 5 * 78 + 4; add(c, I_HEAD, Q_ACCENT, 0, 0, y, W, LH, NULL); y += LH + 12; break;
  case H_POSTERS: y = opts(c, Q_SIZE, y); break;
  case H_CONT: y = row(c, I_SWITCH, Q_LEFT, 0, y, 88, "Time left"); y = head(c, y, "OK on a card"); y = opts(c, Q_CONT, y); break;
  case H_CLOCK: y = opts(c, Q_CLOCK, y); break;
  } else switch (stop) {
  case P_SUBS:
    y = steps(c, SUB_SIZE, y); y = steps(c, SUB_POS, y); y = dots(c, SUB_COLOR, y); y = dots(c, SUB_OUTLINE, y);
    y = steps(c, SUB_BG, y); y = steps(c, SUB_BRIGHT, y); y = steps(c, SUB_FONT, y); break;
  case P_SEEK:
    y = row(c, I_SWITCH, Q_ENDS, 0, y, 88, "When it ends"); y = head(c, y, "Skip with ◀ and ▶");
    for (int i = 0; i < Q[Q_STEP].n; i++) add(c, I_CHIP, Q_STEP, i, i * 78.0f, y, 68, 60, NULL);
    y += 72; break;
  case P_SKIP: y = opts(c, Q_SKIP, y); break;
  }
  c->h = y - 12 + IN;
}

/* ---- where things are ---- */
static float rail_h(void) { return STOP_H * (NSTOP[T.which] - 1) + RAIL_W; }
static float stop_y(float i) { return RAIL_CY - rail_h() / 2 + RAIL_W / 2 + STOP_H * i; }
static float card_y(void) { float y = stop_y((float)T.stop) - T.c.h / 2; return clampf(y, 150, 1040 - T.c.h); }

/* ---- the choice focused, shown in place of the kept one ---- */
static void preview(int on) {
  const Item *t = on && T.in && T.sel < T.c.n && is_choice(&T.c.it[T.sel]) ? &T.c.it[T.sel] : NULL;
  store_preview(t ? q_key(t->q) : NULL, t ? q_opt(t->q, t->i) : NULL); accent_apply();
}

/* ---- moving about ---- */
static int kept_item(void) { for (int i = 0; i < T.c.n; i++) if (is_kept(&T.c.it[i]) && T.c.it[i].q < Q_SUB) return i; for (int i = 0; i < T.c.n; i++) if (focusable(&T.c.it[i])) return i; return 0; }
static void go_stop(int i) {
  if (i == T.stop || i < 0 || i >= NSTOP[T.which]) return;
  T.old = T.c; T.dir = i > T.stop ? 1 : -1; T.stop = i; T.in = 0; T.sceneAt[i] = app_now(); T.stepped = -1;
  tween_set(&T.cf, 0); tween_to(&T.cf, 1, 0.24f, EASE_SNAP); build(&T.c, T.which, i);
  for (int k = 0; k < T.c.n; k++) if (T.c.it[k].kind == I_SWITCH) tween_set(&T.sw, (float)switch_on(T.c.it[k].q));
}
static void focus_box(const Item *t, float *b) { /* x y w h, its corners, how filled */
  float g = t->kind == I_DOT ? 7 : 0;
  b[0] = t->x - g; b[1] = t->y - g; b[2] = t->w + 2 * g; b[3] = t->h + 2 * g; b[4] = fminf(b[3] / 2, t->kind == I_DOT ? 99 : 32); b[5] = !g;
}
static void go_in(int i) {
  T.in = 1; T.sel = i;
  if (T.inK.v < 0.02f) { float b[6]; focus_box(&T.c.it[i], b); tween_set(&T.fx, RAIL_X + RAIL_W / 2 - CARD_X - IN - 36); tween_set(&T.fy, stop_y((float)T.stop) - T.cy.v - 36); tween_set(&T.fw, 72); tween_set(&T.fh, 72); tween_set(&T.fr, 36); tween_set(&T.ff, b[5]); }
}
static int next_item(int k) { /* up and down the nearest line, its column first; left and right on the same line */
  const Item *a = &T.c.it[T.sel]; float ax = a->x + a->w / 2, ay = a->y + a->h / 2, best = 1e9f; int to = -1;
  for (int i = 0; i < T.c.n; i++) {
    const Item *t = &T.c.it[i]; if (i == T.sel || !focusable(t)) continue;
    float dx = t->x + t->w / 2 - ax, dy = t->y + t->h / 2 - ay, q;
    if (k == K_UP || k == K_DOWN) { if (k == K_UP ? t->y + t->h > a->y + 1 : t->y < a->y + a->h - 1) continue; q = fabsf(dy) + 0.4f * fabsf(dx); }
    else { if (fabsf(dy) > fmaxf(a->h, t->h) / 2 || (k == K_LEFT ? dx > -1 : dx < 1)) continue; q = fabsf(dx); }
    if (q < best) { best = q; to = i; }
  }
  return to;
}
static void step(int d) {
  const Item *t = &T.c.it[T.sel];
  if (!substyle_step(t->q - Q_SUB, d)) { nudge_start(&T.nudge, d > 0 ? K_RIGHT : K_LEFT); return; }
  T.stepped = T.sel; T.stepDir = d; T.stepAt = app_now();
}
static void item_ok(void) {
  const Item *t = &T.c.it[T.sel];
  if (t->kind == I_SWITCH) { store_set(Q[t->q].key, switch_on(t->q) ? "false" : "true"); return; }
  if (!is_choice(t) || is_kept(t)) return;
  preview(0); store_set(q_key(t->q), q_opt(t->q, t->i)); accent_apply();
}
static int key(int k) {
  if (!app_key_held()) T.held = 0; else if (T.held && T.in) return 1; /* (the press that went in, still held) */
  if (!T.in) switch (k) {
  case K_UP: case K_DOWN: { int i = T.stop + (k == K_DOWN ? 1 : -1); if (i < 0 || i >= NSTOP[T.which]) nudge_start(&T.nudge, k); else go_stop(i); return 1; }
  case K_OK: case K_LEFT: if (done()) { if (k == K_OK) app_back(); else nudge_start(&T.nudge, k); } else { go_in(kept_item()); T.held = 1; } return 1;
  case K_RIGHT: nudge_start(&T.nudge, k); return 1;
  default: return 0;
  }
  const Item *t = &T.c.it[T.sel];
  switch (k) {
  case K_BACK: T.in = 0; return 1;
  case K_OK: item_ok(); return 1;
  case K_LEFT: case K_RIGHT: if (t->kind == I_STEP) { step(k == K_RIGHT ? 1 : -1); return 1; } /* fall through */
  case K_UP: case K_DOWN: {
    int i = next_item(k);
    if (i >= 0) { T.sel = i; T.sceneAt[T.stop] = app_now(); } else if (k == K_RIGHT) T.in = 0; else nudge_start(&T.nudge, k);
    return 1;
  }
  default: return 0;
  }
}
static void ptr_stop(int i, int u) { (void)u; T.in = 0; go_stop(i); }
static void ptr_item(int i, int u) { (void)u; if (i >= T.c.n || (T.in && T.sel == i)) return; if (!T.in) go_in(i); T.sel = i; T.sceneAt[T.stop] = app_now(); }
static void ptr_step(int i, int d) { ptr_item(i, 0); step(d); }

/* ---- each tick ---- */
static void start(int which, int demo) {
  T.which = which; T.demo = demo; T.on = 1; T.stop = T.in = T.sel = 0; T.at = T.sceneAt[0] = app_now(); T.round = 0; T.stepped = -1; T.nudge = (Nudge){ 0 }; T.seen[0] = T.held = 0;
  build(&T.c, which, 0);
  tween_set(&T.ry, 0); tween_set(&T.cf, 1); tween_set(&T.ch, T.c.h); tween_set(&T.cy, card_y()); tween_set(&T.inK, 0); tween_set(&T.rk, demo); tween_set(&T.sw, 0);
  for (int i = 0; i < MAXSTOP; i++) tween_set(&T.scene[i], !i);
}
static void drop(void) { gfx_target_free(&T.page); gfx_target_free(&T.soft[0]); gfx_target_free(&T.soft[1]); }
static void end(void) { T.on = 0; preview(0); drop(); }
/* Home or the film's still, and its soft copy: when something on it changes, then again while pictures or words are still
   to come, and once after them (they fade in) */
static void page_tick(int pw, int ph) {
  if (T.broken) return;
  unsigned rows = home_rows(!T.seen[0]), miss; const CvTitle *f = home_first(); const char *art = f ? f->banner : ""; char a[sizeof T.seen]; double now = app_now(); int other;
  if (T.page.w != pw || T.page.h != ph) {
    gfx_target_free(&T.page); T.seen[0] = 0;
    if (!gfx_target_create(&T.page, pw, ph) || (!T.soft[0].fbo && (!gfx_target_create(&T.soft[0], SOFT_W, SOFT_H) || !gfx_target_create(&T.soft[1], SOFT_W, SOFT_H)))) { T.broken = 1; drop(); return; }
  }
  snprintf(a, sizeof a, "%d|%u|%u|%s", T.which, rows, cavea_profile_serial(), store_get("contentLang", ""));
  if (T.which == ST_HOME) { size_t n = strlen(a); snprintf(a + n, sizeof a - n, "|%s|%s|%s|%s|%s|%lld", cavea_user_name(), store_get("posterSize", ""), store_get("accent", ""), store_get("contLeft", ""), store_get("clockFormat", ""), (long long)time(NULL) / 60); }
  other = strcmp(a, T.seen); if (other) { snprintf(T.seen, sizeof T.seen, "%s", a); T.seenAt = now; }
  if (!other && (!T.again || now - T.drawnAt < 0.4 || now - T.seenAt > 20)) return;
  T.drawnAt = now; miss = img_missed() + text_missed();
  gfx_target_begin(&T.page, PAGE);
  if (T.which == ST_HOME) { if (!home_still()) ui_glows(1); }
  else {
    float asp = 0, u0, v0, u1, v1; GLuint t = *art ? img_get(art, 1920, 1080, &asp) : 0;
    if (t) { img_cover_uv(asp > 0 ? asp : 16.0f / 9, 16.0f / 9, 0, &u0, &v0, &u1, &v1); gfx_image(t, 0, 0, SB_W, SB_H, WHITE_A(255), u0, v0, u1, v1); gfx_rect(0, 0, SB_W, SB_H, BLACK_A(46)); }
    else ui_glows(1);
  }
  gfx_rrect_h(1160, 0, 760, SB_H, 0, col_alpha(PAGE, 0), col_alpha(PAGE, 0.5f)); /* (the rail and the card are read over it) */
  gfx_target_end();
  if (img_missed() + text_missed() != miss) T.again = 2; else if (T.again && !other) T.again--;
  gfx_target_begin(&T.soft[0], PAGE); gfx_image(T.page.tex, 0, 0, SB_W, SB_H, WHITE_A(255), 0, 1, 1, 0); gfx_target_end();
  for (int i = 0; i < 2; i++) { gfx_blur_pass(&T.soft[1], &T.soft[0], 0); gfx_blur_pass(&T.soft[0], &T.soft[1], 1); }
}
static void tick_all(float dt) {
  Tween *t[] = { &T.ry, &T.cy, &T.ch, &T.cf, &T.inK, &T.fx, &T.fy, &T.fw, &T.fh, &T.fr, &T.ff, &T.rk, &T.sw };
  build(&T.c, T.which, T.stop);
  tween_to(&T.rk, 1, 0.28f, EASE_SNAP); tween_to(&T.ry, (float)T.stop, 0.16f, EASE_SNAP); tween_to(&T.ch, T.c.h, 0.22f, EASE_SNAP); tween_to(&T.cy, card_y(), 0.22f, EASE_SNAP); tween_to(&T.inK, T.in ? 1 : 0, 0.16f, EASE_SNAP);
  if (T.in) { float b[6]; Tween *f[] = { &T.fx, &T.fy, &T.fw, &T.fh, &T.fr, &T.ff }; focus_box(&T.c.it[T.sel], b); for (int i = 0; i < 6; i++) tween_to(f[i], b[i], 0.16f, EASE_SNAP); }
  for (int i = 0; i < T.c.n; i++) if (T.c.it[i].kind == I_SWITCH) tween_to(&T.sw, (float)switch_on(T.c.it[i].q), 0.16f, EASE_SNAP);
  for (size_t i = 0; i < sizeof t / sizeof *t; i++) tween_tick(t[i], dt);
  for (int i = 0; i < MAXSTOP; i++) { tween_to(&T.scene[i], i == T.stop ? 1 : 0, 0.24f, EASE_CSS_EASE); tween_tick(&T.scene[i], dt); }
  nudge_tick(&T.nudge, dt);
}

/* ---- drawing ---- */
static void line(const char *s, float x, float cy, int px, int wt, uint32_t c, float w, int al) { text_draw(s, x, cy - text_line_height(px) / 2.0f, px, wt, c, 0, w, al); }
static void glass(float x, float y, float w, float h, float r, float a, float dark, int seed) {
  lglass_liquid(T.soft[0].tex, x, y, w, h, r, x / SB_W, 1 - y / SB_H, (x + w) / SB_W, 1 - (y + h) / SB_H, a, dark, dark, a, seed, 0);
}
static int is_light(uint32_t c) { return 0.299f * (c >> 16 & 255) + 0.587f * (c >> 8 & 255) + 0.114f * (c & 255) > 170; }
static void draw_item(const Item *t, int i, float X, float Y, float a, int live) {
  float x = X + t->x, y = Y + t->y, cy = Y + ctrl_y(t), R = x + t->w - 28, r = fminf(t->h / 2, 32); char b[64]; int kept = is_kept(t); uint32_t tc = WHITE_A((int)(240 * a));
  if (t->kind == I_HEAD) {
    if (t->lb) { text_draw_wrapped(tr(t->lb), x, y, W, t->nl, 24, 500, WHITE_A((int)(170 * a)), 0, ALIGN_LEFT, LH); return; }
    const char *v = live ? store_get(Q[Q_ACCENT].key, Q[Q_ACCENT].def) : q_kept(Q_ACCENT);
    for (int k = 0; k < NACCENTS; k++) if (!strcmp(ACCENTS[k].key, v)) text_draw(tr(ACCENTS[k].name), x, y, 24, 600, WHITE_A((int)(220 * a)), 0, W, ALIGN_LEFT);
    return;
  }
  if (live && !T.demo && t->kind == I_STEP) { float m = R - 38 - t->vw / 2; hit_add_act(x, y, m - x, t->h, ptr_item, ptr_step, i, -1); hit_add_act(m, y, x + t->w - m, t->h, ptr_item, ptr_step, i, 1); }
  else if (live && !T.demo && t->kind != I_ROW) hit_add(x, y, t->w, t->h, ptr_item, i, 0);
  if (t->kind == I_DOT) {
    uint32_t c = 0xff000000u | (t->q == Q_ACCENT ? ACCENTS[t->i].rgb : (unsigned)strtoul(q_opt(t->q, t->i) + 1, NULL, 16)); float cx = x + t->w / 2;
    gfx_circle(cx, cy, t->w / 2, col_alpha(c, a)); gfx_ring(x, y, t->w, t->h, t->w / 2, 1.5f, WHITE_A((int)(70 * a)));
    if (kept) icon_draw("check", cx - 13, cy - 13, 26, is_light(c) ? RGBA(20, 20, 28, (int)(235 * a)) : WHITE_A((int)(255 * a)));
    return;
  }
  gfx_rrect(x, y, t->w, t->h, r, WHITE_A((int)((t->kind == I_CHIP && kept ? 38 : 14) * a))); gfx_ring(x, y, t->w, t->h, r, 1, WHITE_A((int)((t->kind == I_CHIP && kept ? 60 : 24) * a)));
  if (t->kind == I_CHIP) {
    const char *s = item_label(t, b, sizeof b); int px = 24; while (px > 16 && text_width(s, px, 700, 0) > t->w - 14) px--;
    line(s, x + t->w / 2, cy, px, kept ? 700 : 500, WHITE_A((int)((kept ? 255 : 215) * a)), 0, ALIGN_CENTER);
    if (kept) { gfx_circle(x + t->w - 8, y + 5, 11, RGBA(236, 236, 244, (int)(255 * a))); icon_draw("check", x + t->w - 16, y - 3, 16, RGBA(18, 17, 26, (int)(255 * a))); }
    return;
  }
  text_draw_wrapped(item_label(t, b, sizeof b), x + 28, (t->stack ? y + 14 : cy - t->nl * LH / 2) + (LH - text_line_height(26)) / 2, t->room, t->nl, 26, 500, tc, 0, ALIGN_LEFT, LH);
  if (t->kind == I_OPT && kept) icon_draw("check", R - 28, cy - 14, 28, tc);
  if (t->kind == I_SWITCH) { float k = live ? T.sw.v : (float)switch_on(t->q); gfx_opacity_push(a); gfx_rrect(R - 72, cy - 20, 72, 40, 20, col_mix(WHITE_A(46), WHITE_A(235), k)); gfx_circle(R - 52 + 32 * k, cy, 16, col_mix(WHITE_A(255), RGB(22, 22, 30), k)); gfx_opacity_pop(); }
  if (t->kind == I_STEP) {
    int k = t->q - Q_SUB, wt = substyle_weight_now(k), px = 26; substyle_text(k, b, sizeof b); while (px > 14 && text_width(b, px, wt, 0) > t->vw) px--;
    float e = live && T.stepped == i ? ease_apply(EASE_OUT, clampf((float)((app_now() - T.stepAt) / 0.16), 0, 1)) : 1;
    icon_draw("ps_chr", R - 28, cy - 14, 28, WHITE_A((int)((substyle_room(k, 1) ? 235 : 60) * a))); icon_draw("ps_chl", R - t->vw - 76, cy - 14, 28, WHITE_A((int)((substyle_room(k, -1) ? 235 : 60) * a)));
    line(b, R - 38 - t->vw / 2 + 10 * T.stepDir * (1 - e), cy, px, wt, WHITE_A((int)(240 * a * (0.35f + 0.65f * e))), 0, ALIGN_CENTER);
  }
}
static void draw_card(const Card *c, float X, float Y, float a, int live) {
  if (a <= 0.003f) return;
  text_draw(tr(STOP[T.which][c->stop].name), X, Y + 30, 32, 600, WHITE_A((int)(250 * a)), 0, W, ALIGN_LEFT);
  if (c->stop == NSTOP[T.which] - 1) text_draw_wrapped(tr(ALL_KEPT), X, Y + 92, W, 5, 24, 400, WHITE_A((int)(200 * a)), 0, ALIGN_LEFT, 32);
  for (int i = 0; i < c->n; i++) if (c->it[i].kind != I_DOT) draw_item(&c->it[i], i, X, Y, a, live);
  if (live && T.inK.v > 0.003f) { gfx_opacity_push(T.inK.v * a); gfx_rrect(X + T.fx.v, Y + T.fy.v, T.fw.v, T.fh.v, T.fr.v, WHITE_A((int)(48 * T.ff.v))); gfx_ring(X + T.fx.v, Y + T.fy.v, T.fw.v, T.fh.v, T.fr.v, 2.5f, WHITE_A(255)); gfx_opacity_pop(); }
  for (int i = 0; i < c->n; i++) if (c->it[i].kind == I_DOT) draw_item(&c->it[i], i, X, Y, a, live);
}
static void capsule(float a) {
  const char *s = tr(T.which == ST_HOME ? "Home Studio" : "Player Studio"); float w = 102 + text_width(s, 26, 700, 0), x = T.which == ST_HOME ? (SB_W - w) / 2 : 72, y = (T.which == ST_HOME ? 56 : 52) - 12 * (1 - a);
  glass(x, y, w, 60, 30, a, 0.3f, 3); gfx_opacity_push(a);
  icon_draw(T.which == ST_HOME ? "pf_edit" : "play", x + 28, y + 15, 30, WHITE_A(235)); line(s, x + 72, y + 30, 26, 700, WHITE_A(245), 0, ALIGN_LEFT);
  gfx_opacity_pop();
}
/* the player as each stop sets it, over the still */
static void draw_player(void) {
  const CvTitle *f = home_first(); double at = 2504, len = 6480, t; float a;
  if (f && f->progress > 0.001f && f->progress < 1 && f->at > 0) { len = f->at / f->progress; at = f->progress < 0.8f ? f->at : 0.4 * len; } /* (room for the steps) */
  if ((a = T.scene[P_SUBS].v) > 0.003f) { char s[128]; snprintf(s, sizeof s, "%s", tr("Subtitles appear here")); substyle_lines(s, substyle_rest(), a); }
  if ((a = T.scene[P_SEEK].v) > 0.003f) { /* a press on the arrow each moment, three of them, then back */
    t = app_now() - T.sceneAt[P_SEEK]; int n = (int)(fmod(t, 3.6) / 0.6), d = player_seek_step(); char s[40]; if (n > 3) n = 3;
    player_seek_text(n * d, s, sizeof s);
    gfx_opacity_push(a); gfx_rrect_v(0, SB_H * 0.6f, SB_W, SB_H * 0.4f, T.round, BLACK_A(0), BLACK_A(190)); gfx_rrect_v(0, 0, SB_W, 240, T.round, BLACK_A(120), BLACK_A(0));
    player_bar(fmin(at + n * d, len), len, 0, 0, n > 0, 1, s, n ? 1 : 0); player_clock(len - at); gfx_opacity_pop();
  }
  if ((a = T.scene[P_SKIP].v) > 0.003f && strcmp(store_get("skipIntro", "show"), "off")) {
    t = app_now() - T.sceneAt[P_SKIP]; int self = !strcmp(store_get("skipIntro", "show"), "auto"); double m = self ? fmod(t, 5.4) : t; const char *lb = tr("Skip intro");
    float in = clampf((float)((m - 0.2) / 0.3), 0, 1) * (self ? 1 - clampf((float)((m - 3.8) / 0.25), 0, 1) : 1);
    gfx_opacity_push(a * in); gfx_offset_push(0, 20 * (1 - in)); player_pill(lb, "p_skip", CARD_X - 44 - player_pill_w(lb, "p_skip"), SB_H - 104 - 72, 1, self ? clampf((float)((m - 0.6) / 3), 0, 1) : 0); gfx_offset_pop(); gfx_opacity_pop();
  }
}
static void draw_all(void) {
  float k = T.rk.v, slide = 40 * (1 - k), nx = nudge_x(&T.nudge) * 0.5f, ny = nudge_y(&T.nudge) * 0.5f, H = rail_h(), X = RAIL_X + slide, Y = RAIL_CY - H / 2, cx = X + RAIL_W / 2;
  if (T.which == ST_PLAYER) draw_player();
  capsule(k);
  glass(X, Y, RAIL_W, H, 48, k, 0.2f, 4); gfx_opacity_push(k);
  float dy = stop_y(T.ry.v) + (T.in ? 0 : ny); gfx_circle(cx, dy, 36, WHITE_A((int)(66 - 30 * T.inK.v))); gfx_ring(cx - 36, dy - 36, 72, 72, 36, 2.5f, WHITE_A((int)(255 * (1 - T.inK.v))));
  for (int i = 0; i < NSTOP[T.which]; i++) {
    float e = fmaxf(0, 1 - fabsf(i - T.ry.v)); icon_draw(STOP[T.which][i].icon, cx - 15, stop_y((float)i) - 15, 30, WHITE_A((int)(153 + 102 * e)));
    if (!T.demo) hit_add(X, stop_y((float)i) - STOP_H / 2, RAIL_W, STOP_H, ptr_stop, i, 0);
  }
  gfx_opacity_pop();
  float x = CARD_X + slide + (T.in ? nx : 0), y = T.cy.v + (T.in ? ny : 0), f = T.cf.v;
  glass(x, y, CARD_W, T.ch.v, 36, k, 0.42f, 5);
  gfx_clip_push(x, y - 12, CARD_W, T.ch.v + 12);
  if (f < 0.999f) { gfx_offset_push(0, -10 * T.dir * f); draw_card(&T.old, x + IN, y, k * (1 - clampf(f / 0.6f, 0, 1)), 0); gfx_offset_pop(); }
  gfx_offset_push(0, 10 * T.dir * (1 - f)); draw_card(&T.c, x + IN, y, k * clampf((f - 0.25f) / 0.75f, 0, 1), 1); gfx_offset_pop();
  gfx_clip_pop();
}

/* ---- the page ---- */
static void enter(const void *params) { start(params ? *(const int *)params : T.which, 0); }
static void leave(void) { end(); }
static void tick(float dt) { preview(1); page_tick((int)(SB_W * gfx_scale()), (int)(SB_H * gfx_scale())); tick_all(dt); }
static void draw(void) {
  if (T.page.tex) gfx_image(T.page.tex, 0, 0, SB_W, SB_H, WHITE_A(255), 0, 1, 1, 0); else ui_glows(1);
  draw_all();
}
static Screen Sc = { .enter = enter, .leave = leave, .key = key, .tick = tick, .draw = draw };
Screen *studio_screen(void) { return &Sc; }

/* ---- in Settings: a stop every few seconds, a step into its card and over its choices ---- */
#define DEMO_STOP 4.4
#define DEMO_IN 0.9
#define DEMO_STEP 0.75
void studio_demo_tick(int which, float w, float h, float dt) {
  if (!T.on || !T.demo || T.which != which) start(which, 1);
  double el = fmod(app_now() - T.at, DEMO_STOP * (NSTOP[which] - 1)), ph = fmod(el, DEMO_STOP); int in = ph >= DEMO_IN && ph < DEMO_STOP - 0.5;
  go_stop((int)(el / DEMO_STOP));
  if (which == ST_PLAYER && T.stop == P_SKIP && strcmp(q_kept(Q_SKIP), "off")) in = 0; /* (its button is what is seen) */
  if (in && !T.in) go_in(kept_item()); else if (!in) T.in = 0;
  if (in) {
    int i = kept_item(); for (int s = (int)((ph - DEMO_IN) / DEMO_STEP); s > 0; s--) do i = (i + 1) % T.c.n; while (!focusable(&T.c.it[i]));
    if (i != T.sel) { T.sel = i; T.sceneAt[T.stop] = app_now(); }
  }
  preview(1); page_tick((int)(w * gfx_scale()), (int)(h * gfx_scale())); tick_all(dt); preview(0);
}
void studio_demo_draw(float x, float y, float w, float h, float r) {
  if (!T.on) { gfx_rrect(x, y, w, h, r, PAGE); gfx_ring(x, y, w, h, r, 1.5f, WHITE_A(70)); return; }
  preview(1); T.round = r * SB_W / w;
  if (T.page.tex) gfx_image_round(T.page.tex, x, y, w, h, r, WHITE_A(255), 0, 1, 1, 0); else gfx_rrect(x, y, w, h, r, PAGE);
  gfx_clip_push(x, y, w, h); gfx_offset_push(x, y); gfx_scale_push(w / SB_W, h / SB_H, 0, 0);
  draw_all();
  gfx_scale_pop(); gfx_offset_pop(); gfx_clip_pop();
  gfx_ring(x, y, w, h, r, 1.5f, WHITE_A(70));
  preview(0);
}
void studio_demo_end(void) { if (T.on && T.demo) end(); }
