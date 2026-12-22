/* SPDX-License-Identifier: GPL-3.0-only */
/* Drawing shared by the screens: posters, buttons, the backdrop, the logo, a spinner. */
#ifndef CAVEA_COMMON_H
#define CAVEA_COMMON_H
#include "core/anim.h"
#include "core/cavea.h"
#include "core/hit.h"
#include <stdint.h>
#include <time.h>
/* a picture in a rounded box; focus 0..1 grows it and rings it in the accent */
void ui_card(const char *url, float x, float y, float w, float h, float r, float focus, float alpha);
float ui_button_w(const char *label, const char *icon);
void ui_button(const char *label, const char *icon, float x, float y, float h, float focus);
/* a title's banner behind the page, faded into it on the left and at the bottom */
void ui_backdrop(const char *url, float alpha);
void ui_backdrop_forget(void); /* it was drawn into a small Home: none behind this page */
/* a title's name on one line: a long one smaller, so it shows whole */
void ui_name(const char *name, float x, float y, int px);
/* glass over the page's backdrop (drawn this frame), bending it; on a page without one the plain glass. k 1 at rest,
   seed: each piece's light wanders at its own pace */
void ui_glass(float x, float y, float w, float h, float r, float k, int seed);
/* a title over the page: its badges, name, year and kind (with the IMDb score where asked), description */
void ui_hero(const CvTitle *t, float x, float y, int px, int lines, int imdb);
void ui_logo(float x, float y, float h);
void ui_spinner(float cx, float cy, float r, float alpha);
void ui_fmt_time(double sec, char *out, int cap);
/* a title's access as a pill ("AVOD" Free, "SVOD" Subscription, or Included with a paid plan, "EST" Buy or Owned): its width, 0 for none */
float ui_access_badge(const char *access, int bought, float x, float y, float h, float alpha);
void ui_progress(float x, float y, float w, float h, float k); /* watched, along a card's bottom */
/* the pointer resting at a row's left or right edge scrolls it that way. Asked each tick: row = the one it is over (-1
   none), pos = how far that is scrolled (0..max), in layout units; the new pos comes back, e->going while it moves */
typedef struct { int row, dir, going; float t; } UiEdge;
float ui_edge_scroll(UiEdge *e, int row, float pos, float max, float dt);
/* a key of the remote as drawn on it, then what it does; cy the middle. The width taken comes back */
float ui_key_hint(float x, float cy, int key, const char *label, uint32_t col);
void ui_clock(time_t t, char *out, int cap); /* "15:30" or "3:30 PM", as Settings says */
const char *ui_lang_name(const char *code);  /* "ka": Georgian */
/* a page without a picture: two wide glows of the accent drifting behind it */
void ui_glows(float alpha);
void ui_glows_col(float alpha, uint32_t col);
/* a menu of one choice: a dark glassy panel of rows, the chosen one ticked, eight in view, the rest scrolled to */
typedef struct { int i; Tween in, top, hl; } UiMenu; /* i: the row focused */
void ui_menu_open(UiMenu *m, int n, int chosen);
int ui_menu_move(UiMenu *m, int n, int d); /* 0: nothing that way */
void ui_menu_tick(UiMenu *m, float dt);
/* its left at x (right: its right), under y; focus(i) on a row pointed at, close on a click beside it */
void ui_menu_draw(UiMenu *m, const char *const *labels, int n, int chosen, float x, int right, float y, float minW, float nudgeY, HitFn focus, HitFn close);
void ui_chevron(float cx, float cy, float k, uint32_t c); /* down; k 1 turned over, its menu open */
#endif
