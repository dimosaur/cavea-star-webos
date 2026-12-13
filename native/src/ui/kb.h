/* SPDX-License-Identifier: GPL-3.0-only */
/* The app's own keyboard, Georgian and English: what is typed in a field, the letters under it. (A TV has only the
   keyboards its owner added, and its own covers the page.) */
#ifndef CAVEA_KB_H
#define CAVEA_KB_H
#include "core/anim.h"
#include "core/hit.h"
#include <stddef.h>
#define KB_W 544.0f
#define KB_FIELD 76.0f
typedef struct { int ka, caps /* a word's first letter is a capital */, r, c, placed; Tween kx, ky, kw; } Kb;
enum { KB_EDGE, KB_MOVED, KB_TYPED };
int kb_key(Kb *k, int key, char *s, size_t cap); /* KB_EDGE: nothing that way */
int kb_type(char *s, size_t cap, const char *utf8); /* 1 taken */
int kb_erase(char *s);
void kb_tick(Kb *k, float dt);
/* on: it has the focus, pushed by nx, ny; focus(row, key) on a key pointed at */
void kb_draw(Kb *k, const char *s, const char *hint, const char *icon, float x, float y, int on, float nx, float ny, HitFn focus);
#endif
