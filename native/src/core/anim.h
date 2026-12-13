/* Motion: values that glide to a target with an easing curve, ticked once per frame. The curves
   are the ones the web app used (cubic-bezier(.2,.8,.2,1) and friends), approximated by named
   easings so every screen moves the same way. */
#ifndef SB_ANIM_H
#define SB_ANIM_H
#include <math.h>

typedef enum { EASE_OUT = 0, EASE_CSS_EASE, EASE_ROW, EASE_SNAP, EASE_WEB, EASE_OUT_BACK, EASE_IN_OUT } Ease;
static inline float ease_bezier(float x1, float y1, float x2, float y2, float x);

typedef struct {
  float from, to, v;      /* start, target, current */
  float t, dur;           /* seconds elapsed / duration */
  Ease ease;
  int on;
} Tween;

static inline float ease_apply(Ease e, float x) {
  if (x <= 0) return 0; if (x >= 1) return 1;
  switch (e) {
    case EASE_CSS_EASE: return ease_bezier(.25f, .1f, .25f, 1, x);
    case EASE_ROW: return ease_bezier(.25f, 1, .5f, 1, x);
    case EASE_SNAP: return ease_bezier(.23f, 1, .32f, 1, x);
    case EASE_WEB: return ease_bezier(.2f, .8f, .2f, 1, x);
    case EASE_OUT_BACK: { float c = 0.936f, y = x - 1; return 1 + (c + 1) * y * y * y + c * y * y; }
    case EASE_IN_OUT: return x < 0.5f ? 2 * x * x : 1 - powf(-2 * x + 2, 2) / 2;
    default: return 1 - powf(1 - x, 3);  /* EASE_OUT ~ cubic-bezier(.2,.8,.2,1) */
  }
}
/* the whole app's motion, one knob: every tween, timer and glide runs this share of the time it asks for */
#define ANIM_SPEED 0.83f
static inline void tween_set(Tween *t, float v) { t->from = t->to = t->v = v; t->on = 0; t->t = 0; }
static inline void tween_to(Tween *t, float target, float dur, Ease e) {
  if (t->to == target && (t->on || t->v == target)) return;
  t->from = t->v; t->to = target; t->t = 0; dur *= ANIM_SPEED; t->dur = dur > 0 ? dur : 0.0001f; t->ease = e; t->on = 1;
  if (dur <= 0) { t->v = target; t->on = 0; }
}
static inline int tween_tick(Tween *t, float dt) {
  if (!t->on) return 0;
  t->t += dt; float x = t->t / t->dur;
  if (x >= 1) { t->v = t->to; t->on = 0; return 1; }
  t->v = t->from + (t->to - t->from) * ease_apply(t->ease, x); return 1;
}

/* a spring: s goes to `to` with a little give */
typedef struct { float s, v; } Spring;
static inline void spring_step(Spring *p, float to, float dt) {
  if (dt > 0.033f) dt = 0.033f;
  p->v += ((to - p->s) * 260 - p->v * 22) * dt; p->s += p->v * dt;
}

/* a one-shot timer: 0..1 over dur seconds */
typedef struct { float t, dur; int on; } Timer1;
static inline void timer_start(Timer1 *t, float dur) { t->t = 0; t->dur = dur * ANIM_SPEED; t->on = 1; }
static inline void timer_tick(Timer1 *t, float dt) { if (t->on && (t->t += dt) >= t->dur) t->on = 0; }
static inline float timer_x(const Timer1 *t) { return t->on ? (t->dur > 0 ? t->t / t->dur : 1) : 1; }

/* a CSS cubic-bezier(x1,y1,x2,y2) at progress x (0..1): the web's exact curves where a named easing is too far off */
static inline float ease_bezier(float x1, float y1, float x2, float y2, float x) {
  if (x <= 0) return 0; if (x >= 1) return 1;
  float lo = 0, hi = 1, t = x;
  for (int i = 0; i < 18; i++) { float u = 1 - t, bx = 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t; if (bx < x) lo = t; else hi = t; t = (lo + hi) / 2; }
  float u = 1 - t; return 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t;
}
static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
/* one glide for every highlight, pill and ring that moves with the focus, so nothing moves differently */
#define GLIDE_EASE EASE_ROW
#define GLIDE_DUR 0.28f
#endif
