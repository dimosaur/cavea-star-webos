/* Vector icons: SVG paths (assets/icons.json) rasterised at the size they are drawn, kept as
   alpha textures. Pixel-sharp at any size. */
#ifndef SB_ICON_H
#define SB_ICON_H
#include <stdint.h>
void icon_init(const char *assetDir);
/* draws icon `name` fitted in a size x size box at (x, y) */
void icon_draw(const char *name, float x, float y, float size, uint32_t color);
/* a path filled into a px x px coverage mask (free() it), its points moved by m (x' = m0 x + m2 y + m4, y' = m1 x + m3 y + m5);
   box: its own bounds, x y w h */
unsigned char *icon_path_mask(const char *d, const float *m, int px, float *box);
#endif
