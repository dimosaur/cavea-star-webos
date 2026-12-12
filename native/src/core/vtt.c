/* SPDX-License-Identifier: GPL-3.0-only */
#include "core/vtt.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* "01:02:03.456", "02:03.456" (and a comma, as SRT has it) */
static int stamp(const char **s, double *out) {
  const char *p = *s; double v = 0; int parts = 0;
  while (*p == ' ' || *p == '\t') p++;
  for (;;) {
    char *e; long n = strtol(p, &e, 10);
    if (e == p || n < 0) return 0;
    v = v * 60 + n; parts++; p = e;
    if (*p != ':') break;
    p++;
  }
  if (parts < 2) return 0;
  if (*p == '.' || *p == ',') { double k = 0.1; for (p++; *p >= '0' && *p <= '9'; p++, k /= 10) v += (*p - '0') * k; }
  *s = p; *out = v;
  return 1;
}
static int timing(const char *l, double *from, double *to) {
  if (!stamp(&l, from)) return 0;
  while (*l == ' ' || *l == '\t') l++;
  if (strncmp(l, "-->", 3)) return 0;
  l += 3;
  return stamp(&l, to) && *to > *from;
}
/* a cue's words without its tags, its entities as characters; in place */
static void plain(char *s) {
  static const struct { const char *e, *c; } ENT[] = { { "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&#39;", "'" },
                                                       { "&nbsp;", " " }, { "&lrm;", "" }, { "&rlm;", "" } };
  char *w = s;
  while (*s) {
    if (*s == '<' && (isalpha((unsigned char)s[1]) || s[1] == '/' || (isdigit((unsigned char)s[1]) && isdigit((unsigned char)s[2])))) { char *e = strchr(s, '>'); if (e) { s = e + 1; continue; } }
    if (*s == '&') {
      size_t i = 0, n = sizeof ENT / sizeof *ENT;
      while (i < n && strncmp(s, ENT[i].e, strlen(ENT[i].e))) i++;
      if (i < n) { size_t l = strlen(ENT[i].c); memcpy(w, ENT[i].c, l); w += l; s += strlen(ENT[i].e); continue; }
    }
    *w++ = *s++;
  }
  *w = 0;
}
static char *next_line(char **s) { /* NULL at the end; \n, \r\n and \r all end one */
  char *l = *s;
  if (!*l) return NULL;
  char *e = l + strcspn(l, "\r\n");
  if (*e) { int crlf = e[0] == '\r' && e[1] == '\n'; *e = 0; e += crlf ? 2 : 1; }
  *s = e;
  return l;
}
static int by_time(const void *a, const void *b) {
  const VttCue *x = a, *y = b;
  return x->from < y->from ? -1 : x->from > y->from ? 1 : x->i - y->i;
}

/* t on a line of its own, cut between characters where it does not fit; the new length */
static size_t add(char *out, size_t cap, size_t n, const char *t) {
  size_t nl = n > 0, l = strlen(t);
  if (n + nl + 1 >= cap) return n;
  if (l > cap - 1 - n - nl) { l = cap - 1 - n - nl; while (l && (t[l] & 0xc0) == 0x80) l--; }
  if (!l) return n;
  if (nl) out[n++] = '\n';
  memcpy(out + n, t, l); out[n + l] = 0;
  return n + l;
}

Vtt *vtt_parse(const char *data, size_t len) {
  char *buf = malloc(len + 1), *s = buf, *l;
  if (!buf) return NULL;
  memcpy(buf, data, len); buf[len] = 0;
  Vtt *v = calloc(1, sizeof *v); int cap = 0;
  l = next_line(&s);
  while (l) {
    double from, to;
    if (!timing(l, &from, &to)) { l = next_line(&s); continue; }
    char text[1024]; size_t n = 0; text[0] = 0;
    while ((l = next_line(&s)) && *l && !strstr(l, "-->")) { plain(l); n = add(text, sizeof text, n, l); } /* (a timing ends it too) */
    if (!text[0]) continue;
    if (v->n == cap) v->cues = realloc(v->cues, (cap = cap ? cap * 2 : 256) * sizeof *v->cues);
    v->cues[v->n] = (VttCue){ from, to, strdup(text), v->n }; v->n++;
  }
  free(buf);
  if (!v->n) { vtt_free(v); return NULL; }
  qsort(v->cues, v->n, sizeof *v->cues, by_time);
  return v;
}
void vtt_free(Vtt *v) {
  if (!v) return;
  for (int i = 0; i < v->n; i++) free(v->cues[i].text);
  free(v->cues); free(v);
}
size_t vtt_at(const Vtt *v, double t, char *out, size_t cap) {
  size_t n = 0; out[0] = 0;
  for (int i = 0; v && i < v->n && v->cues[i].from <= t; i++)
    if (t < v->cues[i].to) n = add(out, cap, n, v->cues[i].text);
  return n;
}
