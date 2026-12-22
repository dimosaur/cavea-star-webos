/* SPDX-License-Identifier: GPL-3.0-only */
/* "Who's watching?", as StremioOrigin's and the website's: the account's profiles as a row of their cavea.plus pictures,
   shown when the app starts where there is more than one (Settings > Profiles turns that off), a new one added, and any
   of them changed or deleted. */
#ifndef CAVEA_WHOS_H
#define CAVEA_WHOS_H
#include "core/app.h"
#include "core/cavea.h"
Screen *whos_screen(void);
void whos_start(void);       /* at the app's start: the page, where it is asked for */
void whos_known(int ok);     /* the profiles came (after the start or a sign-in), or did not */
void whos_open(void);
void whos_add(void);         /* straight to a new profile */
void whos_edit(void);        /* to choose the one to change or delete */
const CvProfile *prof_now(void); /* the profile in use, NULL before it is known */
void prof_draw(const CvProfile *p, float cx, float cy, float d, float alpha); /* its picture, round */
uint32_t prof_color(const CvProfile *p); /* that picture's main colour */
#endif
