/* SPDX-License-Identifier: GPL-3.0-only */
/* How the subtitles look, from StremioOrigin's player: their size, font, colour, outline, background, brightness and
   place, drawn over the picture, and the card at the top that sets one of them while the film plays on behind it. */
#ifndef CAVEA_SUBSTYLE_H
#define CAVEA_SUBSTYLE_H
enum { SUB_SIZE, SUB_FONT, SUB_COLOR, SUB_OUTLINE, SUB_BG, SUB_BRIGHT, SUB_POS, SUB_DELAY, SUB_NSTYLES };
const char *substyle_name(int k);                       /* the row's: "Size", "Font"... */
/* its value at a row's right end (right, cy), in words or as a swatch; returns the width taken */
float substyle_value(int k, float right, float cy, unsigned col);
float substyle_rest(void);                              /* the lines' bottom, over the screen's, the controls away */
double substyle_delay(void);                            /* seconds the lines come later by; this film's only */
void substyle_reset_delay(void);
void substyle_lines(char *text, float bottom, float a); /* the lines, centred (text is cut up) */
/* the card: a = how far in it is. Its keys: 1 the choice moved, 0 nothing that way (a nudge) */
int substyle_key(int k, int key);
void substyle_card(int k, float a, float nx, float ny);
#endif
