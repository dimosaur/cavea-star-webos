/* Pictures: fetched and decoded on worker threads (disk cache in between), scaled there to the
   size they are shown at, uploaded on the main thread, kept under a memory budget. Screens ask
   for a texture every frame; 0 means "not yet" (and starts the load). */
#ifndef SB_IMG_H
#define SB_IMG_H
#include "ui/gl.h"

void   img_init(void);
/* w,h = the size the picture is shown at (layout units); the decode scales to cover it. Returns the
   texture or 0. Also reports the texture's own aspect so the caller can cover-crop. */
GLuint img_get(const char *url, int w, int h, float *aspect);
/* the same picture made to fit the box exactly (fit 0: stretched to it, 1: cover-cropped at the
   centre, 2: cover-cropped from the top, 3: as 1 and softened) with its corners rounded by `radius` (layout units), so it
   draws with the plain image program. A variant of its own; shares the download with img_get. */
GLuint img_get_shaped(const char *url, int w, int h, float radius, int fit);
int    img_loaded(const char *url);      /* 1 when ready */
unsigned img_missed(void);               /* counts the pictures asked for and not there yet (still to come) */
void   img_pump(void);                   /* uploads finished decodes; call per frame (bounded work) */
void   img_frame(void);                  /* marks the frame (for eviction) */
void   img_release_unused(int keepMb);   /* evicts least recently drawn textures over the budget */
void   img_set_budget_mb(int mb);        /* the picture memory allowed */
void   img_set_draw_scale(float s);      /* surface pixels per layout unit when below 1: pictures are decoded at the size really drawn */
/* computes cover-crop uv for drawing a texture of aspect `ta` into a box of aspect `ba`, anchored at the top (posters) or centre */
void   img_cover_uv(float ta, float ba, int anchorTop, float *u0, float *v0, float *u1, float *v1);
#endif
