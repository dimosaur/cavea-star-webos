/* SPDX-License-Identifier: GPL-3.0-only */
/* The top bar, as StremioOrigin's: Settings and Search in a pill of glass at the left, Films, Home, Series and Watchlist
   in one capsule in the middle, whose profile it is and the time at the right. Left / Right open those four as they pass
   over them; OK opens the others; Down or OK goes into the page. OK on the name offers the other profiles.
   Watchlist is there only while something is on it. */
#ifndef CAVEA_TABS_H
#define CAVEA_TABS_H
int  tabs_on(void);     /* the bar has the focus */
void tabs_focus(void);  /* onto the page shown */
void tabs_off(void);
int  tabs_key(int k);   /* the bar's, while it has the focus */
void tabs_tick(float dt);
void tabs_draw(void);   /* after the page's backdrop */
void tabs_draw_bare(void); /* its two ends alone, at rest: for a small Home */
void tabs_draw_over(void); /* after the page: the other profiles' pictures under the name */
void tabs_fly(float x, float y, float d); /* the profile's picture flies from there into the bar of the next page */
/* around what a page draws: it glides in from the side of the tab opened */
void tabs_page_push(void);
void tabs_page_pop(void);
#endif
