/* SPDX-License-Identifier: GPL-3.0-only */
/* What the pointer can land on, from StremioOrigin: each screen registers its rectangles while it draws (a later one is
   on top), with what pointing at it does (focus) and what a click on it does (act). Without act a click is the OK key
   on the focused thing; with it, act runs on release over the same thing. */
#ifndef CAVEA_HIT_H
#define CAVEA_HIT_H
typedef void (*HitFn)(int a, int b);
typedef struct { float x, y, w, h; HitFn focus, act; int a, b; } Hit;
void hit_begin(void); /* each frame, before drawing */
void hit_add(float x, float y, float w, float h, HitFn focus, int a, int b);
void hit_add_act(float x, float y, float w, float h, HitFn focus, HitFn act, int a, int b); /* pointing focuses, a click acts */
const Hit *hit_at(float x, float y);       /* the topmost one, or NULL */
const Hit *hit_find(const Hit *like);      /* the same element in this frame's rectangles */
int hit_same(const Hit *a, const Hit *b);  /* the same element (not the same rectangle) */
#endif
