/* SPDX-License-Identifier: GPL-3.0-only */
/* Drawing shared by the screens: posters, buttons, the backdrop, the logo, a spinner. */
#ifndef CAVEA_COMMON_H
#define CAVEA_COMMON_H
#include <stdint.h>
/* a picture in a rounded box; focus 0..1 grows it and rings it in the accent */
void ui_card(const char *url, float x, float y, float w, float h, float r, float focus, float alpha);
float ui_button_w(const char *label, const char *icon);
void ui_button(const char *label, const char *icon, float x, float y, float h, float focus);
/* a title's banner behind the page, faded into it on the left and at the bottom */
void ui_backdrop(const char *url, float alpha);
/* a title's name on one line: a long one smaller, so it shows whole */
void ui_name(const char *name, float x, float y, int px);
void ui_logo(float x, float y, float h);
void ui_spinner(float cx, float cy, float r, float alpha);
void ui_fmt_time(double sec, char *out, int cap);
/* a title's access as a pill ("AVOD" Free, "SVOD" Subscription, "EST" Buy or Owned): its width, 0 for none */
float ui_access_badge(const char *access, int bought, float x, float y, float h, float alpha);
void ui_progress(float x, float y, float w, float h, float k); /* watched, along a card's bottom */
/* the pointer resting at a row's left or right edge scrolls it that way. Asked each tick: row = the one it is over (-1
   none), pos = how far that is scrolled (0..max), in layout units; the new pos comes back, e->going while it moves */
typedef struct { int row, dir, going; float t; } UiEdge;
float ui_edge_scroll(UiEdge *e, int row, float pos, float max, float dt);
#endif
