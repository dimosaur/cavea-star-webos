/* Text: FreeType rasterising, HarfBuzz shaping, FriBidi ordering. A line of text is shaped and
   drawn once into an alpha texture and kept in a cache keyed by its text, size, weight and
   width limit; drawing a cached line is one quad. Inter is the UI face.
   Anything else (emoji, symbols, CJK, Korean, Arabic, Hebrew, Thai, Indic...) takes the first system font
   that has it, per cluster (the TV's /usr/share/fonts, macOS's fonts in the preview), mapped on
   first need; emoji are drawn monochrome in the text colour, flags as a country-code tag, and a
   character no font has is dropped (never a box). */
#ifndef SB_TEXT_H
#define SB_TEXT_H
#include <stdint.h>

enum { ALIGN_LEFT = 0, ALIGN_CENTER = 1, ALIGN_RIGHT = 2 };

#define TEXT_SUBFONTS 3
int  text_init(const char *assetDir, float surfaceScale);
/* a weight that draws in a subtitle font: 1 Roboto, 2 Montserrat, 3 Roboto Slab (0 the app's); a font lacking a letter
   of a run leaves that run in the app's own */
int  text_sub_weight(int weight, int font);
void text_frame_begin(void);     /* call per frame, before drawing */
void text_gc(void);              /* drops lines not drawn lately (call when a screen changes) */

/* layout metrics for a font size: the line box height */
int  text_line_height(int px);

/* Measures without drawing (shapes; cached too) */
float text_width(const char *utf8, int px, int weight, float tracking);
unsigned text_missed(void); /* counts the lines asked for and not drawn yet (still with the text thread) */

/* Draws a single line at (x, y = top of the line box). Returns the drawn width. */
float text_draw(const char *utf8, float x, float y, int px, int weight, uint32_t color, float tracking, float maxW, int align);

/* Wraps into at most maxLines lines of maxW; the last line gets an ellipsis when cut. Draws them
   lineHeight apart (0 = the font's). Returns the number of lines drawn. */
int text_draw_wrapped(const char *utf8, float x, float y, float maxW, int maxLines, int px, int weight, uint32_t color, float tracking, int align, float lineHeight);
/* how many lines the wrap would take (for layout), without drawing */
int text_wrap_count(const char *utf8, float maxW, int maxLines, int px, int weight, float tracking);
#endif
