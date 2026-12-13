#include "ui/glass.h"
#include "core/app.h"
#include <math.h>

static float lightAt;
void lglass_light(float at) { lightAt = at; }
/* the shell that every pill and button of the bar and the player share */
void lglass_shell(float x, float y, float w, float h, float r, uint32_t body, float k) {
  if (k <= 0.004f) return;
  gfx_shadow(x, y + fminf(h * 0.18f, 16), w, h, r, fminf(h * 0.6f, 40), BLACK_A((int)(70 * fminf(k, 1))));
  if (body >> 24) gfx_rrect(x, y, w, h, r, col_alpha(body, fminf(k, 1)));
  gfx_rrect(x, y, w, h, r, acc_a(0.07f * fminf(k, 1.4f))); /* the accent's tint */
  gfx_rrect_v(x, y, w, h, r, WHITE_A((int)(fminf(30 * k, 70))), WHITE_A(0)); /* the sheen from the top */
  gfx_ring(x, y, w, h, r, fminf(h * 0.12f, 5), RGBA(176, 128, 255, (int)(fminf(16 * k, 28)))); /* the edge bending the light violet, as the liquid glass's does */
  gfx_ring(x, y, w, h, r, 1, WHITE_A((int)(fminf(36 * k, 90))));
  gfx_glare_at(x, y, w, h, r, -2, WHITE_A((int)(0.55f * fminf(k, 1.4f) * 255)), lightAt); /* the sweep out of sight: its rim and its glint at the top left alone */
}
void lglass_liquid(GLuint t, float x, float y, float w, float h, float r, float u0, float v0, float u1, float v1, float alpha, float dl, float dr, float k, int seed, int small) {
  if (k <= 0.004f) return;
  if (!t || alpha <= 0.004f || !gfx_has_liquid()) { lglass_shell(x, y, w, h, r, RGBA(16, 16, 24, 110), k); return; }
  float n = (float)seed, tm = (float)app_now() * (1 + 0.13f * n) + 17.0f * n, p = 2.39f * n, kk = fminf(k, 1.4f);
  float su = 0.5f + 0.4f * (0.55f * sinf(tm * 0.27f + p) + 0.3f * sinf(tm * 0.43f + 2.0f + 1.7f * p) + 0.15f * sinf(tm * 0.71f + 4.4f + 2.3f * p)), sv = 0.32f + 0.1f * sinf(tm * 0.33f + 1.0f + p);
  gfx_shadow(x, y + 12, w, h, r, 40, BLACK_A((int)(64 * fminf(k, 1))));
  if (alpha < 0.999f) gfx_rrect(x, y, w, h, r, RGBA(16, 16, 24, (int)(110 * fminf(k, 1) * (1 - alpha))));
  gfx_liquid(t, x, y, w, h, r, fminf(h * 0.5f, 30), alpha * fminf(k, 1), su, sv, (small ? 0.6f : 1.0f) * fminf(1, 80 / h), u0, v0, u1, v1);
  gfx_rrect_h(x, y, w, h, r, col_alpha(PAGE, dl * alpha), col_alpha(PAGE, dr * alpha));
  gfx_rrect(x, y, w, h, r, RGBA(10, 10, 16, (int)(18 * kk)));
  gfx_rrect(x, y, w, h, r, acc_a(0.08f * k));
  gfx_rrect_v(x, y, w, h, r, WHITE_A((int)(fminf(28 * k, 70))), WHITE_A(0));
  gfx_ring(x, y, w, h, r, 1, WHITE_A((int)(fminf(34 * k, 90))));
  gfx_glare_at(x, y, w, h, r, -2, WHITE_A((int)((small ? 0.17f : 0.28f) * kk * 255)), su - 0.12f);
}
void lglass_accent(float x, float y, float w, float h, float r, float a) { /* the lit one: accent glass, its sheen crossing it from corner to corner, a thin glassy edge in a lighter accent */
  if (a <= 0.004f) return;
  gfx_shadow(x, y + fminf(h * 0.18f, 16), w, h, r, fminf(h * 0.6f, 40), BLACK_A((int)(70 * fminf(a, 1)))); /* (a plain shadow: no accent glow) */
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
