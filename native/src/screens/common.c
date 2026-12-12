/* SPDX-License-Identifier: GPL-3.0-only */
#include "screens/common.h"
#include "core/app.h"
#include "core/tr.h"
#include "ui/gfx.h"
#include "ui/icon.h"
#include "ui/img.h"
#include "ui/text.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

void ui_card(const char *url, float x, float y, float w, float h, float r, float focus, float alpha) {
  float s = 1 + 0.07f * focus, cw = w * s, ch = h * s, cx = x - (cw - w) / 2, cy = y - (ch - h) / 2;
  if (focus > 0.01f) gfx_shadow(cx, cy + 10, cw, ch, r, 34, BLACK_A((int)(150 * focus * alpha)));
  gfx_rrect(cx, cy, cw, ch, r, col_alpha(RGB(34, 28, 48), alpha));
  GLuint t = url && *url ? img_get_shaped(url, (int)w, (int)h, r, 1) : 0;
  if (t) gfx_image(t, cx, cy, cw, ch, WHITE_A((int)(255 * alpha)), 0, 0, 1, 1);
  if (focus > 0.01f) {
    gfx_ring_out(cx, cy, cw, ch, r, 4, col_alpha(ACC | 0xff000000u, focus * alpha));
    gfx_glare(cx, cy, cw, ch, r, 0.3f, WHITE_A((int)(40 * focus * alpha)));
  }
}

float ui_button_w(const char *label, const char *icon) {
  return text_width(label, 30, 600, 0) + (icon ? 44 : 0) + 64;
}
void ui_button(const char *label, const char *icon, float x, float y, float h, float focus) {
  float w = ui_button_w(label, icon);
  uint32_t bg = col_mix(WHITE_A(36), ACC | 0xff000000u, focus), fg = col_mix(WHITE_A(230), WHITE_A(255), focus);
  if (focus > 0.01f) gfx_shadow(x, y + 6, w, h, h / 2, 24, acc_a(0.45f * focus));
  gfx_rrect(x, y, w, h, h / 2, bg);
  float tx = x + 32;
  if (icon) { icon_draw(icon, tx, y + (h - 32) / 2, 32, fg); tx += 44; }
  text_draw(label, tx, y + (h - 38) / 2, 30, 600, fg, 0, w, ALIGN_LEFT);
}

void ui_backdrop(const char *url, float alpha) {
  if (!url || !*url) return;
  float asp = 0;
  GLuint t = img_get(url, 1920, 1080, &asp); /* asked for even unseen: its fade starts once it is here */
  if (!t || alpha <= 0) return;
  float u0, v0, u1, v1; img_cover_uv(asp > 0 ? asp : 16.0f / 9, 16.0f / 9, 0, &u0, &v0, &u1, &v1);
  gfx_image(t, 0, 0, SB_W, SB_H, WHITE_A((int)(255 * alpha)), u0, v0, u1, v1);
  gfx_rect(0, 0, SB_W, SB_H, col_alpha(PAGE, 0.3f * alpha));
  gfx_rrect_h(0, 0, SB_W * 0.8f, SB_H, 0, col_alpha(PAGE, 0.97f * alpha), col_alpha(PAGE, 0));
  gfx_rrect_v(0, SB_H * 0.35f, SB_W, SB_H * 0.65f, 0, col_alpha(PAGE, 0), col_alpha(PAGE, alpha));
}

#define NAME_W 1300.0f
#define NAME_MIN 40
void ui_name(const char *name, float x, float y, int px) {
  float w = text_width(name, px, 800, -0.5f);
  int p = w > NAME_W ? (int)(px * NAME_W / w) : px;
  if (p < NAME_MIN) p = NAME_MIN;
  text_draw(name, x, y + (text_line_height(px) - text_line_height(p)) / 2, p, 800, WHITE_A(255), -0.5f, NAME_W, ALIGN_LEFT);
}

void ui_logo(float x, float y, float h) {
  float w = text_draw("cavea", x, y, (int)h, 800, WHITE_A(255), -0.5f, 400, ALIGN_LEFT);
  float d = h * 0.5f, cx = x + w + 4 + d / 2, cy = y + h * 0.3f;
  gfx_circle(cx, cy, d / 2, ACC | 0xff000000u);
  gfx_rect(cx - d * 0.26f, cy - d * 0.05f, d * 0.52f, d * 0.1f, WHITE_A(255));
  gfx_rect(cx - d * 0.05f, cy - d * 0.26f, d * 0.1f, d * 0.52f, WHITE_A(255));
}

void ui_spinner(float cx, float cy, float r, float alpha) {
  float t = (float)app_now() * 5;
  for (int i = 0; i < 10; i++) {
    float a = t + i * 0.45f, k = (i + 1) / 10.0f;
    gfx_circle(cx + cosf(a) * r, cy + sinf(a) * r, r * 0.14f + r * 0.06f * k, col_alpha(ACC2 | 0xff000000u, k * alpha));
  }
}

void ui_fmt_time(double sec, char *out, int cap) {
  int s = sec > 0 ? (int)sec : 0;
  if (s >= 3600) snprintf(out, cap, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
  else snprintf(out, cap, "%d:%02d", s / 60, s % 60);
}

float ui_access_badge(const char *access, int bought, float x, float y, float h, float alpha) {
  const char *l; uint32_t c;
  if (!strcmp(access, "AVOD")) { l = tr("Free"); c = RGB(28, 140, 84); }
  else if (!strcmp(access, "SVOD")) { l = tr("Subscription"); c = ACC | 0xff000000u; }
  else if (!strcmp(access, "EST")) { l = bought ? tr("Owned") : tr("Buy"); c = RGB(196, 118, 20); }
  else return 0;
  int px = (int)(h * 0.56f); float w = text_width(l, px, 700, 0) + h * 0.8f;
  gfx_rrect(x, y, w, h, h / 2, col_alpha(c, 0.92f * alpha));
  text_draw(l, x + h * 0.4f, y + (h - text_line_height(px)) / 2, px, 700, WHITE_A((int)(255 * alpha)), 0, w, ALIGN_LEFT);
  return w;
}
void ui_progress(float x, float y, float w, float h, float k) {
  if (k > 1) k = 1;
  float bx = x + 14, bw = w - 28, by = y + h - 18;
  gfx_rrect(bx, by, bw, 6, 3, BLACK_A(140));
  gfx_rrect(bx, by, bw * (k < 0.04f ? 0.04f : k), 6, 3, ACC);
}

#define EDGE_L 100.0f
#define EDGE_R 130.0f
#define EDGE_WAIT 0.25f /* on the way past an edge: nothing */
float ui_edge_scroll(UiEdge *e, int row, float pos, float max, float dt) {
  float px = 0, py, in = 0; int dir = 0;
  if (row >= 0 && app_pointer_on()) {
    app_pointer_at(&px, &py);
    if (px > SB_W - EDGE_R && pos < max - 0.5f) { dir = 1; in = (px - (SB_W - EDGE_R)) / EDGE_R; }
    else if (px < EDGE_L && pos > 0.5f) { dir = -1; in = (EDGE_L - px) / EDGE_L; }
  }
  if (row != e->row || dir != e->dir) { e->row = row; e->dir = dir; e->t = 0; }
  if (dir) e->t += dt;
  e->going = dir && e->t > EDGE_WAIT;
  if (!e->going) return pos;
  app_pointer_busy();
  float ramp = fminf(1, (e->t - EDGE_WAIT) / 0.5f), v = (450 + 750 * fminf(1, in)) * ramp; /* faster towards the screen's edge */
  return dir > 0 ? fminf(max, pos + v * dt) : fmaxf(0, pos - v * dt); /* (the keys may have left it a little past max) */
}
