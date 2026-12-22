/* SPDX-License-Identifier: GPL-3.0-only */
#include "core/app.h"
#include "core/hit.h"
#include "core/keys.h"
#include "core/store.h"
#include "platform/plat.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define STACK_MAX 8
static Screen *screens[SCR_N];
static Scr stack[STACK_MAX];
static int depth, quitting, held;
static unsigned frame;
static double lastKeyAt;
static char toast[400]; /* (Georgian: 3 bytes a letter) */
static float toastLeft;

uint32_t ACC = 0xffd840fb, ACC2 = 0xffe57dff, ACC3 = 0xfff0b3ff, ACC_FG = 0xffffffff; /* 0xAARRGGBB */
/* (all of a middling lightness: white words are read on every one) */
const Accent ACCENTS[] = { { "cavea", "Cavea", 0xd840fb }, { "violet", "Violet", 0x8c5cff }, { "blue", "Blue", 0x3b74f0 }, { "sky", "Sky blue", 0x2a93d5 }, { "turquoise", "Turquoise", 0x12999a },
  { "green", "Green", 0x1f9d57 }, { "gold", "Gold", 0xc48a0c }, { "orange", "Orange", 0xe8681c }, { "red", "Red", 0xe0454a }, { "pink", "Pink", 0xec4899 }, { "grey", "Grey", 0x717a8c } };
const int NACCENTS = sizeof ACCENTS / sizeof *ACCENTS;
void accent_apply(void) {
  const char *k = store_get("accent", "cavea"); int i = 0;
  for (int j = 0; j < NACCENTS; j++) if (!strcmp(ACCENTS[j].key, k)) i = j;
  ACC = 0xff000000u | ACCENTS[i].rgb; ACC2 = i ? col_mix(ACC, 0xffffffffu, 0.26f) : 0xffe57dff; ACC3 = i ? col_mix(ACC, 0xffffffffu, 0.6f) : 0xfff0b3ff;
}
uint32_t acc_a(float a) { return col_alpha(ACC | 0xff000000u, a); }

void app_init(void) { lastKeyAt = app_now(); }
void app_register(Scr s, Screen *sc) { screens[s] = sc; }
static Screen *cur(void) { return depth ? screens[stack[depth - 1]] : NULL; }
Scr app_screen(void) { return depth ? stack[depth - 1] : SCR_N; }
int app_quitting(void) { return quitting; }
void app_quit(void) { quitting = 1; }

static void ptr_new_page(void);
static void enter(Scr s, const void *params) {
  Screen *sc = screens[s];
  ptr_new_page();
  if (sc && sc->enter) sc->enter(params);
  text_gc();
}
void app_go(Scr s, const void *params) {
  if (cur() && cur()->leave) cur()->leave();
  if (depth == STACK_MAX) { memmove(stack, stack + 1, sizeof stack[0] * (STACK_MAX - 1)); depth--; }
  stack[depth++] = s;
  enter(s, params);
}
void app_replace(Scr s, const void *params) {
  if (cur() && cur()->leave) cur()->leave();
  depth = 0;
  stack[depth++] = s;
  enter(s, params);
}
void app_tab(Scr s) {
  if (cur() && cur()->leave) cur()->leave();
  depth = 1;
  if (stack[0] != s) stack[depth++] = s;
  enter(s, NULL);
}
void app_background(void) { if (cur() && cur()->background) cur()->background(); }
void app_close(void) {
  if (depth && cur()->leave) cur()->leave();
  depth = 0;
}
void app_back(void) {
  if (depth <= 1) { quitting = 1; return; }
  if (cur()->leave) cur()->leave();
  depth--;
  enter(stack[depth - 1], NULL); /* NULL: back to it, its state kept */
}

static int okAgain;
void app_ok_repeats(void) { okAgain = 1; }
static void key_core(int k, int down, int repeat) {
  if (!down) { held = 0; return; }
  held = repeat;
  lastKeyAt = app_now();
  if (!repeat) okAgain = 0;
  else if (k == K_OK && !okAgain) return; /* (held: one press) */
  if (repeat && k == K_BACK && app_screen() != SCR_LOGIN) return; /* (held: one step back, not out of the app; the sign-in erases with it) */
  if (k == K_EXIT) { quitting = 1; return; }
  Screen *sc = cur();
  if (sc && sc->key && sc->key(k)) return;
  if (k == K_BACK) app_back();
}
/* ---- the Magic Remote pointer, as StremioOrigin has it (timings measured there on LG TVs):
   pointing moves the same highlight the arrows move, while nothing scrolls under the hand; the brake: while the thing
   under the pointer is still moving the pointer must stand still 150 ms first. A click is OK on what it points at; a
   few targets act by themselves, on release. A click and an OK key within 150 ms are one press. The wheel is Up / Down,
   one step per notch (70 ms apart at most). An arrow key puts the pointer away; it comes back only with a real
   movement: nothing in the first 350 ms, then 32 px from where the hand started again. In the player the remote is a
   plain remote: no pointer, a click is OK. */
#define PTR_SETTLE 0.15
#define PTR_DEDUPE 0.15
#define PTR_WHEEL 0.07
#define PTR_ARROW_WIN 0.35
#define PTR_ARROW_DIST 32
#define PTR_ARROW_PAUSE 0.3
#define PTR_IDLE 5.0
static struct {
  int on, dirty, hasHv, down /* 1 OK held, 2 act on release */, eatUp, eatOk, okPtr, arrowHid, anchor, tvHid, gone /* not over the app */;
  float x, y, hx, hy, ax, ay;
  Hit hv, act;
  double movedAt, okKeyAt, clickAt, wheelAt, arrowAt, tremAt, activeAt, hushAt;
} PTR;
static int in_player(void) { return app_screen() == SCR_PLAYER; }
int app_pointer_on(void) { return PTR.on; }
void app_pointer_at(float *x, float *y) { *x = PTR.x; *y = PTR.y; }
static void ptr_show(void) {
  PTR.arrowHid = PTR.gone = 0; PTR.activeAt = app_now();
  if (PTR.tvHid) { PTR.tvHid = 0; plat_pointer_visible(1); }
  if (!PTR.on) { PTR.on = 1; PTR.hasHv = 0; }
}
static void ptr_hide(void) { PTR.on = 0; PTR.hasHv = 0; }
static void ptr_put_away(void) { ptr_hide(); if (!PTR.tvHid) { PTR.tvHid = 1; plat_pointer_visible(0); } } /* the TV's own pointer too, as its own apps do */
static void ptr_hush(void) { /* (asked again at most each second: a hand moving during a film asks it all the time) */
  PTR.on = 0; PTR.hasHv = 0;
  if (!PTR.tvHid || app_now() - PTR.hushAt > 1) { PTR.hushAt = app_now(); PTR.tvHid = 1; plat_pointer_visible(0); }
}
/* a hand's tremble after an arrow press is not a movement */
static int ptr_tremor(double now) {
  if (!PTR.arrowHid) return 0;
  if (now - PTR.arrowAt < PTR_ARROW_WIN) return 1;
  if (!PTR.anchor || now - PTR.tremAt > PTR_ARROW_PAUSE) { PTR.anchor = 1; PTR.ax = PTR.x; PTR.ay = PTR.y; }
  PTR.tremAt = now;
  float dx = PTR.x - PTR.ax, dy = PTR.y - PTR.ay;
  return dx * dx + dy * dy < PTR_ARROW_DIST * PTR_ARROW_DIST;
}
static void ptr_new_page(void) { PTR.hasHv = 0; PTR.dirty = 0; } /* (what is under a still pointer on a new page takes the focus only once it moves) */
static void ptr_keep(const Hit *h) { PTR.hv = *h; PTR.hasHv = 1; PTR.hx = h->x + h->w / 2; PTR.hy = h->y + h->h / 2; }
/* the brake: the element the pointer last focused moved (a scroll) or went away -> note when */
static void ptr_settle(double now) {
  if (!PTR.hasHv) return;
  const Hit *e = hit_find(&PTR.hv);
  if (!e) { PTR.movedAt = now; PTR.hasHv = 0; return; }
  float cx = e->x + e->w / 2, cy = e->y + e->h / 2;
  if (fabsf(cx - PTR.hx) > 3 || fabsf(cy - PTR.hy) > 3) PTR.movedAt = now;
  PTR.hx = cx; PTR.hy = cy;
}
/* after each frame is drawn (its rectangles registered): what the pointer moved onto takes the focus */
static void ptr_frame(void) {
  if (in_player()) { if (PTR.on) ptr_hush(); PTR.dirty = 0; return; }
  double now = app_now();
  if (PTR.on && !PTR.down && now - PTR.activeAt > PTR_IDLE && plat_pointer_can_hide()) ptr_put_away(); /* a still hand: away, as on the TV's own screens */
  if (!PTR.on || !PTR.dirty || PTR.down) return; /* (pressed: a tremble must not move the press onto the next card) */
  PTR.dirty = 0;
  ptr_settle(now);
  const Hit *d = hit_at(PTR.x, PTR.y);
  if (!d || !d->focus || (PTR.hasHv && hit_same(d, &PTR.hv))) return;
  if (PTR.movedAt && now - PTR.movedAt < PTR_SETTLE) { PTR.dirty = 1; return; } /* the page still moving under it */
  d->focus(d->a, d->b); ptr_keep(d);
}
void app_pointer_move(float x, float y) {
  if (x == PTR.x && y == PTR.y) return;
  PTR.x = x; PTR.y = y;
  if (in_player()) { ptr_hush(); return; }
  if (ptr_tremor(app_now())) { PTR.activeAt = app_now(); return; }
  ptr_show(); lastKeyAt = app_now(); PTR.dirty = 1;
}
void app_pointer_button(int down, float x, float y) {
  double now = app_now();
  PTR.x = x; PTR.y = y;
  if (down) {
    lastKeyAt = now;
    if (PTR.okKeyAt && now - PTR.okKeyAt < PTR_DEDUPE) { PTR.eatUp = 1; return; } /* the OK key of this same press came first */
    PTR.clickAt = now;
    if (in_player()) { ptr_hush(); PTR.down = 1; key_core(K_OK, 1, 0); return; }
    ptr_show();
    const Hit *d = hit_at(x, y);
    if (!d) return;
    if (d->act) { PTR.act = *d; PTR.down = 2; return; }
    if (!d->focus) return;
    d->focus(d->a, d->b); ptr_keep(d); PTR.down = 1; key_core(K_OK, 1, 0);
    return;
  }
  if (PTR.eatUp) { PTR.eatUp = 0; return; }
  int dn = PTR.down; PTR.down = 0;
  if (dn == 1) key_core(K_OK, 0, 0);
  else if (dn == 2) { const Hit *d = hit_at(x, y); if (d && hit_same(d, &PTR.act)) PTR.act.act(PTR.act.a, PTR.act.b); } /* released on it */
}
void app_pointer_busy(void) { PTR.activeAt = PTR.movedAt = app_now(); PTR.dirty = 1; }
/* over the TV's keyboard no movement arrives: the pointer is not the app's to put away, nor OK its click */
void app_pointer_leave(void) {
  if (PTR.down == 1) key_core(K_OK, 0, 0);
  ptr_hide(); PTR.gone = 1; PTR.down = PTR.okPtr = PTR.dirty = 0;
}
/* the wheel = the Up / Down arrows (Left / Right for a sideways one), a step per notch; the pointer stays out */
void app_pointer_wheel(float dx, float dy) {
  double now = app_now();
  if ((!dx && !dy) || now - PTR.wheelAt < PTR_WHEEL) return;
  PTR.wheelAt = now; PTR.activeAt = now;
  int k = dy > 0 ? K_UP : dy < 0 ? K_DOWN : dx > 0 ? K_RIGHT : K_LEFT;
  key_core(k, 1, 0); key_core(k, 0, 0);
}
/* the TV showed or hid its pointer by itself */
static void ptr_system(int show) {
  if (!show) { ptr_hide(); return; }
  if (in_player()) { ptr_hush(); return; }
  if (PTR.gone) { if (PTR.tvHid) { PTR.tvHid = 0; plat_pointer_visible(1); } return; }
  if (PTR.arrowHid) {
    if (app_now() - PTR.arrowAt < PTR_ARROW_WIN) { PTR.tvHid = 1; plat_pointer_visible(0); } /* woken by an arrow press's tremble: away again */
    else if (PTR.tvHid) { PTR.tvHid = 0; PTR.activeAt = app_now(); plat_pointer_visible(1); } /* the hand took the remote: the TV's pointer back, the app's waits for a real movement */
    return;
  }
  ptr_show();
}
void app_key(int k, int down, int repeat) {
  if (k == K_CURSOR_SHOW || k == K_CURSOR_HIDE) { if (down) ptr_system(k == K_CURSOR_SHOW); return; } /* a notice from the TV, not a key */
  double now = app_now();
  if (down && k == K_OK && !repeat) { /* the click of this same press came first */
    PTR.eatOk = 0; /* (a release can be missing: the TV's keyboard sends Enter without one) */
    if ((PTR.down && !PTR.okPtr) || (PTR.clickAt && now - PTR.clickAt < PTR_DEDUPE)) { PTR.eatOk = 1; return; }
    PTR.okKeyAt = now;
  }
  if (!down && k == K_OK && PTR.eatOk) { PTR.eatOk = 0; return; }
  if (k == K_OK && (PTR.on || PTR.okPtr) && !in_player()) { /* OK with the pointer out is its click, where it points (the TV's norm) */
    if (down && !repeat) { PTR.okKeyAt = 0; PTR.okPtr = 1; app_pointer_button(1, PTR.x, PTR.y); PTR.okKeyAt = now; }
    else if (!down) { PTR.okPtr = 0; app_pointer_button(0, PTR.x, PTR.y); }
    return;
  }
  if (down && k >= K_LEFT && k <= K_DOWN) { ptr_put_away(); PTR.arrowHid = 1; PTR.arrowAt = now; PTR.anchor = 0; } /* every arrow re-arms it */
  key_core(k, down, repeat);
}

void app_text(const char *utf8) { Screen *sc = cur(); if (sc && sc->text) sc->text(utf8); }
void app_tick(float dt) {
  frame++;
  if (toastLeft > 0) toastLeft -= dt;
  Screen *sc = cur();
  if (sc && sc->tick) sc->tick(dt);
}
void app_draw(void) {
  Screen *sc = cur();
  hit_begin();
  if (sc && sc->draw) sc->draw();
  if (toastLeft > 0) {
    float a = toastLeft < 0.4f ? toastLeft / 0.4f : 1, w = text_width(toast, 30, 500, 0) + 64;
    gfx_rrect((SB_W - w) / 2, SB_H - 140, w, 64, 32, BLACK_A((int)(200 * a)));
    text_draw(toast, SB_W / 2, SB_H - 140 + 16, 30, 500, WHITE_A((int)(255 * a)), 0, SB_W - 200, ALIGN_CENTER);
  }
  ptr_frame(); /* (the pointer looks at what was just drawn) */
}
void app_toast_for(const char *msg, float secs) { snprintf(toast, sizeof toast, "%s", msg); toastLeft = secs; }
void app_toast(const char *msg) { app_toast_for(msg, 3.5f); }

double app_now(void) { return SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency(); }
unsigned app_frame(void) { return frame; }
float app_idle(void) { return (float)(app_now() - lastKeyAt); }
int app_key_held(void) { return held; }
void nudge_start(Nudge *n, int k) {
  float dx = k == K_LEFT ? -1 : k == K_RIGHT ? 1 : 0, dy = k == K_UP ? -1 : k == K_DOWN ? 1 : 0;
  if (!dx && !dy) return;
  if (n->t.on) return; /* a held key lets the push finish instead of restarting it */
  n->dx = dx * 14; n->dy = dy * 10; timer_start(&n->t, 0.36f);
}
void nudge_tick(Nudge *n, float dt) { timer_tick(&n->t, dt); }
static float nudge_k(const Nudge *n) {
  if (!n->t.on) return 0;
  float x = timer_x(&n->t); x = 1 - powf(1 - x, 2);
  if (x < 0.32f) return x / 0.32f;
  if (x < 0.7f) return 1 - (x - 0.32f) / 0.38f * 1.16f;
  return -0.16f * (1 - (x - 0.7f) / 0.3f);
}
float nudge_x(const Nudge *n) { return n->dx * nudge_k(n); }
float nudge_y(const Nudge *n) { return n->dy * nudge_k(n); }
