/* SPDX-License-Identifier: GPL-3.0-only */
/* Small SVG pictures (Cavea's profile avatars): shapes in a flat colour, a linear gradient or a pattern, pictures inside
   them (PNG, in the file itself), clips and groups, moved and turned. Anything else in a file is passed over. */
#ifndef CAVEA_SVGPIC_H
#define CAVEA_SVGPIC_H
#include <stddef.h>
int svgpic_is(const unsigned char *data, size_t len);
unsigned char *svgpic_render(const unsigned char *data, size_t len, int px); /* px x px RGBA (free() it), or NULL */
#endif
