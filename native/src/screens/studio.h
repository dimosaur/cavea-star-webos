/* SPDX-License-Identifier: GPL-3.0-only */
/* Home Studio and Player Studio, as StremioOrigin's: how Home and the player look, set on Home and on a film themselves.
   A rail of glass at the right goes from one thing to the next, a card beside it holds its choices; the choice focused is
   shown at once, OK keeps it. In Settings each plays by itself in a small picture. */
#ifndef CAVEA_STUDIO_H
#define CAVEA_STUDIO_H
enum { ST_HOME, ST_PLAYER };
/* the small picture: which of them, each tick it shows; end puts everything back and lets its pictures go */
void studio_demo_tick(int which, float w, float h, float dt);
void studio_demo_draw(float x, float y, float w, float h, float r);
void studio_demo_end(void);
#endif
