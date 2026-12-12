/* Glass, drawn with plain shapes: no blur is ever drawn per frame. */
#ifndef SB_GLASS_H
#define SB_GLASS_H
#include "ui/gfx.h"
#include "core/anim.h"
/* a see-through shell (body: its colour, 0 none; k 1 at rest, more when lit), the lit accent one */
void  lglass_shell(float x, float y, float w, float h, float r, uint32_t body, float k);
void  lglass_accent(float x, float y, float w, float h, float r, float a);
void  lglass_tint(float x, float y, float w, float h, float r, uint32_t col, float a); /* a selection's glass in any colour */
void  lglass_switch(float x, float y, float w, float h, float k, float c, int lit); /* a switch: knob at k, colours turned c, on a lit row */
float lglass_stretch(float *s, float *last, float x, float dt); /* a moving pill's stretch (0..1, kept in s and last) */
#endif
