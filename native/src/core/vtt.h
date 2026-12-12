/* SPDX-License-Identifier: GPL-3.0-only */
/* WebVTT subtitles: a whole file into cues in time order, and the words to show at a moment. */
#ifndef CAVEA_VTT_H
#define CAVEA_VTT_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { double from, to; char *text; /* plain, its lines split by \n */ int i; /* its place in the file */ } VttCue;
typedef struct { VttCue *cues; int n; } Vtt;
Vtt *vtt_parse(const char *data, size_t len); /* NULL: no cue in it */
void vtt_free(Vtt *v);
/* every cue on at t, the first one on top; returns its length, 0 for none */
size_t vtt_at(const Vtt *v, double t, char *out, size_t cap);
#ifdef __cplusplus
}
#endif
#endif
