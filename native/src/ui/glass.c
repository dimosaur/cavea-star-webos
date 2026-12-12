#include "ui/glass.h"
#include "core/app.h"
#include <math.h>

/* the shell that every pill and button of the bar and the player share */
void lglass_shell(float x, float y, float w, float h, float r, uint32_t body, float k) {
  if (k <= 0.004f) return;
  gfx_shadow(x, y + h * 0.18f, w, h, r, fminf(h * 0.6f, 40), BLACK_A((int)(70 * fminf(k, 1))));
  if (body >> 24) gfx_rrect(x, y, w, h, r, col_alpha(body, fminf(k, 1)));
  gfx_rrect(x, y, w, h, r, acc_a(0.07f * fminf(k, 1.4f))); /* the accent's tint */
  gfx_rrect_v(x, y, w, h, r, WHITE_A((int)(fminf(30 * k, 70))), WHITE_A(0)); /* the sheen from the top */
  gfx_ring(x, y, w, h, r, fminf(h * 0.12f, 5), RGBA(176, 128, 255, (int)(fminf(16 * k, 28)))); /* the edge bending the light violet, as the liquid glass's does */
  gfx_ring(x, y, w, h, r, 1, WHITE_A((int)(fminf(36 * k, 90))));
  gfx_glare(x, y, w, h, r, -2, WHITE_A((int)(0.55f * fminf(k, 1.4f) * 255))); /* the sweep out of sight: its rim and its glint at the top left alone */
}
void lglass_accent(float x, float y, float w, float h, float r, float a) { /* the lit one: accent glass, its sheen crossing it from corner to corner, a thin glassy edge in a lighter accent */
  if (a <= 0.004f) return;
  gfx_shadow(x, y + h * 0.18f, w, h, r, fminf(h * 0.6f, 40), BLACK_A((int)(70 * fminf(a, 1)))); /* (a plain shadow: no accent glow) */
  gfx_rrect_v(x, y, w, h, r, col_alpha(ACC2 | 0xff000000u, 0.94f * a), col_alpha(ACC | 0xff000000u, 0.94f * a));
  gfx_rrect_h(x, y, w, h, r, WHITE_A((int)(40 * a)), WHITE_A(0)); gfx_rrect_v(x, y, w, h, r, WHITE_A((int)(34 * a)), WHITE_A(0)); /* the sheen: brightest at the top left, gone by the bottom right */
  gfx_rrect_v(x, y + h * 0.5f, w, h * 0.5f, r, BLACK_A(0), BLACK_A((int)(26 * a))); /* (and the lower edge a touch deeper) */
  gfx_ring(x, y, w, h, r, 1.5f, col_alpha(col_mix(ACC2 | 0xff000000u, 0xffffffffu, 0.55f), 0.85f * a)); /* the thin glassy edge, in the accent's own light */
  gfx_ring(x + 1.5f, y + 1.5f, w - 3, h - 3, r > 1.5f ? r - 1.5f : 0, 1, WHITE_A((int)(30 * a)));
}
/* a selection in glass of any colour (body col): its sheen crossing it from the top-left corner to the bottom-right,
   the lower edge a touch deeper, a thin glassy outline in a lighter shade of the colour and a faint inner line */
void lglass_tint(float x, float y, float w, float h, float r, uint32_t col, float a) {
  if (a <= 0.004f) return; uint32_t c = col | 0xff000000u; float ca = ((col >> 24) & 255) / 255.0f * a;
  gfx_rrect(x, y, w, h, r, col_alpha(c, ca));
  gfx_rrect_h(x, y, w, h, r, WHITE_A((int)(40 * a)), WHITE_A(0)); gfx_rrect_v(x, y, w, h, r, WHITE_A((int)(34 * a)), WHITE_A(0));
  gfx_rrect_v(x, y + h * 0.5f, w, h * 0.5f, r, BLACK_A(0), BLACK_A((int)(26 * ca)));
  gfx_ring(x, y, w, h, r, 1.5f, col_alpha(col_mix(c, 0xffffffffu, 0.55f), 0.85f * a));
  gfx_ring(x + 1.5f, y + 1.5f, w - 3, h - 3, r > 1.5f ? r - 1.5f : 0, 1, WHITE_A((int)(30 * a)));
}
/* a moving pill's stretch from its speed (units a second): 0..1, smoothed in s */
float lglass_stretch(float *s, float *last, float x, float dt) { float v = dt > 0 ? fabsf(x - *last) / dt : 0; *last = x; *s += (fminf(v / 2600.0f, 1) - *s) * fminf(1, dt * 14); return *s; }
/* a switch in glass: the track glass, turning to accent glass as it comes on (white glass on a lit row), the knob a glass
   bead that stretches into a capsule as it travels and rounds again as it lands; k where the knob is (0 off, 1 on), c
   how far its colours have turned, lit a focused (accent) row */
void lglass_switch(float x, float y, float w, float h, float k, float c, int lit) {
  float r = h / 2;
  lglass_shell(x, y, w, h, r, lit ? WHITE_A(40) : RGBA(20, 20, 28, 120), 0.9f);
  if (c > 0.004f) { if (lit) { gfx_rrect(x, y, w, h, r, WHITE_A((int)(235 * c))); gfx_rrect_v(x, y, w, h, r, WHITE_A(0), BLACK_A((int)(24 * c))); } else lglass_accent(x, y, w, h, r, c); }
  float kd = h - 8, st = sinf(3.14159f * fminf(fmaxf(k, 0), 1)), kw = kd * (1 + 0.45f * st), kx = x + 4 + (w - 8 - kd) * k - (kw - kd) / 2, ky = y + 4; /* the bead, stretched mid-way */
  uint32_t kc = lit ? col_mix(WHITE_A(255), ACC | 0xff000000u, c) : WHITE_A(255);
  gfx_shadow(kx, ky + 2, kw, kd, kd / 2, 6, BLACK_A(90));
  gfx_rrect(kx, ky, kw, kd, kd / 2, kc);
  gfx_rrect_v(kx, ky, kw, kd, kd / 2, WHITE_A(lit && c > 0.5f ? 60 : 0), BLACK_A(28)); /* rounded: a little shade at its foot */
  gfx_rrect_v(kx + kw * 0.18f, ky + 2, kw * 0.64f, kd * 0.42f, kd * 0.21f, WHITE_A(150), WHITE_A(0)); /* its highlight */
  gfx_ring(kx, ky, kw, kd, kd / 2, 1, WHITE_A(lit && c > 0.5f ? 120 : 200));
}
