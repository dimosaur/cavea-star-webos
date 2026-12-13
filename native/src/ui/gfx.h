/* The renderer: every screen draws itself each frame with these calls, in a 1920x1080 layout
   space that is scaled to the real surface. Quads are batched into one stream per shader
   (shapes with rounded corners and soft edges, pictures, text) and flushed when the
   shader, texture or clip changes. Only GLES2-level GL is used, so the same code runs on the TV
   (GLES2) and the Mac preview (OpenGL 2.1). */
#ifndef SB_GFX_H
#define SB_GFX_H
#include <stdint.h>
#include "ui/gl.h"

#define SB_W 1920.0f
#define SB_H 1080.0f

/* colours are 0xAARRGGBB */
#define RGBA(r, g, b, a) ((uint32_t)(((a) & 255) << 24 | ((r) & 255) << 16 | ((g) & 255) << 8 | ((b) & 255)))
#define RGB(r, g, b) RGBA(r, g, b, 255)
#define WHITE_A(a) RGBA(255, 255, 255, (a))
#define BLACK_A(a) RGBA(0, 0, 0, (a))
static inline uint32_t col_alpha(uint32_t c, float k) { /* multiply the alpha */
  float a = ((c >> 24) & 255) * k; if (a < 0) a = 0; if (a > 255) a = 255;
  return (c & 0x00ffffffu) | ((uint32_t)(a + 0.5f) << 24); }
static inline uint32_t col_mix(uint32_t a, uint32_t b, float t) {
  uint32_t o = 0; for (int s = 0; s < 32; s += 8) { float x = (a >> s) & 255, y = (b >> s) & 255; o |= (uint32_t)(x + (y - x) * t + 0.5f) << s; }
  return o; }

typedef struct { float x, y, w, h; } SbRect;
static inline SbRect rect(float x, float y, float w, float h) { SbRect r = { x, y, w, h }; return r; }

int  gfx_init(int surfaceW, int surfaceH);
void gfx_resize(int surfaceW, int surfaceH);
void gfx_begin(uint32_t clear);   /* clears to the colour (alpha included: the video shows through alpha 0) */
void gfx_end(void);               /* flushes what is left */
float gfx_scale(void);            /* surface pixels per layout unit */
void  gfx_xform_point(float *x, float *y);   /* layout -> surface pixels, through the offset and scale stacks */

/* shapes (SDF rounded rectangles) */
void gfx_rect(float x, float y, float w, float h, uint32_t color);
void gfx_rrect(float x, float y, float w, float h, float radius, uint32_t color);
void gfx_rrect_v(float x, float y, float w, float h, float radius, uint32_t top, uint32_t bottom); /* vertical gradient */
void gfx_rrect_h(float x, float y, float w, float h, float radius, uint32_t left, uint32_t right);
void gfx_ring(float x, float y, float w, float h, float radius, float thickness, uint32_t color);  /* outline, drawn inside */
void gfx_ring_out(float x, float y, float w, float h, float radius, float thickness, uint32_t color); /* outline outside the rect */
void gfx_shadow(float x, float y, float w, float h, float radius, float blur, uint32_t color);
void gfx_glare(float x, float y, float w, float h, float radius, float pos, uint32_t color); /* a soft slanted band of light across a rounded box; pos 0..1 from its left edge to its right */
void gfx_glare_at(float x, float y, float w, float h, float radius, float pos, uint32_t color, float at); /* its glint `at` further along the top */
void gfx_circle(float cx, float cy, float r, uint32_t color);

int  gfx_live_shapes(int on); /* 1: rounded shapes worked out in the shader (sizes that change every frame); returns what it was */

/* textures */
GLuint gfx_tex_create(const unsigned char *px, int w, int h, int channels); /* channels 1 (alpha) or 4 */
void   gfx_tex_recycle(GLuint t); /* a picture's texture let go: kept a moment for the next one of its size */
void   gfx_tex_free(GLuint tex);
void   gfx_tex_fade_in(GLuint tex); /* a picture that just arrived fades in over 0.2 s wherever it is drawn */
void gfx_image(GLuint tex, float x, float y, float w, float h, uint32_t tint, float u0, float v0, float u1, float v1);
/* a target's picture in a rounded box (its corners worked out in the shader) */
void gfx_image_round(GLuint tex, float x, float y, float w, float h, float radius, uint32_t tint, float u0, float v0, float u1, float v1);
/* liquid glass: a rounded box showing `tex` (a soft picture of what is behind it, uv of the box's part of it) bent at
   the edges by `pull` units, and by a spot of light at (su, sv) of the box, sk strong */
int  gfx_has_liquid(void);
void gfx_liquid(GLuint tex, float x, float y, float w, float h, float radius, float pull, float alpha, float su, float sv, float sk, float u0, float v0, float u1, float v1);
/* an alpha texture (text) coloured */
void gfx_alpha_tex_uv(GLuint tex, float x, float y, float w, float h, uint32_t color, float u0, float v0, float u1, float v1);
void gfx_tex_update(GLuint tex, const unsigned char *px, int x, int y, int w, int h, int channels); /* replaces a part of a texture */

/* offscreen pictures: draw once into a texture, then show it as one quad (the texture is upside
   down: show it with v0 = 1, v1 = 0) */
typedef struct { GLuint tex, fbo; int w, h; } GfxTarget;
int  gfx_target_create(GfxTarget *t, int w, int h);   /* 0 when the driver cannot draw into textures */
void gfx_target_free(GfxTarget *t);
/* what is drawn between the two goes into it, the layout over its whole; between frames only (in a tick), one at a time */
void gfx_target_begin(GfxTarget *t, uint32_t clear);
void gfx_target_end(void);
void gfx_blur_pass(GfxTarget *dst, const GfxTarget *src, int vertical); /* src, softened one way, into dst */
unsigned gfx_frame(void);                             /* frames begun so far */
void gfx_set_screen_fbo(GLuint fbo);                  /* frames go to this framebuffer instead of the window (0 = the window) */

/* state */
void gfx_clip_push(float x, float y, float w, float h);  /* intersects with the current clip */
void gfx_clip_pop(void);
void gfx_opacity_push(float k);   /* multiplies the alpha of everything drawn until the pop */
void gfx_opacity_pop(void);
void gfx_offset_push(float dx, float dy); /* translates everything drawn until the pop */
void gfx_offset_pop(void);
void gfx_scale_push(float sx, float sy, float ox, float oy); /* scales around (ox,oy), layout units */
void gfx_scale_pop(void);
#endif
