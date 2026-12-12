/* SPDX-License-Identifier: GPL-3.0-only */
#include "core/hit.h"
#include "ui/gfx.h"
#include <stddef.h>
#define MAXHIT 256
static Hit hits[MAXHIT];
static int n;
void hit_begin(void) { n = 0; }
/* kept where they are seen: the offset and scale they were drawn with apply */
static void add(float x, float y, float w, float h, HitFn focus, HitFn act, int a, int b) {
  if (n >= MAXHIT) return;
  float x0 = x, y0 = y, x1 = x + w, y1 = y + h;
  gfx_xform_point(&x0, &y0); gfx_xform_point(&x1, &y1);
  hits[n++] = (Hit){ x0, y0, x1 - x0, y1 - y0, focus, act, a, b };
}
void hit_add(float x, float y, float w, float h, HitFn focus, int a, int b) { add(x, y, w, h, focus, NULL, a, b); }
void hit_add_act(float x, float y, float w, float h, HitFn focus, HitFn act, int a, int b) { add(x, y, w, h, focus, act, a, b); }
const Hit *hit_at(float x, float y) {
  for (int i = n - 1; i >= 0; i--) { const Hit *t = &hits[i]; if (x >= t->x && x < t->x + t->w && y >= t->y && y < t->y + t->h) return t; }
  return NULL;
}
int hit_same(const Hit *a, const Hit *b) { return a && b && a->focus == b->focus && a->act == b->act && a->a == b->a && a->b == b->b; }
const Hit *hit_find(const Hit *like) { for (int i = n - 1; i >= 0; i--) if (hit_same(&hits[i], like)) return &hits[i]; return NULL; }
