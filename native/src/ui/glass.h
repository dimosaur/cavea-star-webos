/* Glass: no blur is ever drawn per frame. */
#ifndef SB_GLASS_H
#define SB_GLASS_H
#include "ui/gfx.h"
#include "core/anim.h"
/* a see-through shell (body: its colour, 0 none; k 1 at rest, more when lit), the lit accent one */
void  lglass_shell(float x, float y, float w, float h, float r, uint32_t body, float k);
/* the liquid one, over the picture `t` behind it (uv of the box's part of it, alpha how far that picture has faded in;
   t 0: the shell), shaded as the page is there: the page's colour at `dl` on its left to `dr` on its right. seed: each
   piece's light wanders at its own pace. small: a pill's softer touch */
void  lglass_liquid(GLuint t, float x, float y, float w, float h, float r, float u0, float v0, float u1, float v1, float alpha, float dl, float dr, float k, int seed, int small);
void  lglass_light(float at); /* where the light is on the next shells, along their top (0 the left corner), until set again */
void  lglass_accent(float x, float y, float w, float h, float r, float a);
void  lglass_tint(float x, float y, float w, float h, float r, uint32_t col, float a); /* a selection's glass in any colour */
void  lglass_switch(float x, float y, float w, float h, float k, float c, int lit); /* a switch: knob at k, colours turned c, on a lit row */
float lglass_stretch(float *s, float *last, float x, float dt); /* a moving pill's stretch (0..1, kept in s and last) */
#endif
