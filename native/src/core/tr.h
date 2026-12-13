/* SPDX-License-Identifier: GPL-3.0-only */
/* The app's own words in the language chosen in Settings. The English text is the key; one not in tr.c's table stays
   as it is. A format keeps its conversions, in the same order. */
#pragma once
const char *tr(const char *en) __attribute__((format_arg(1)));
/* where one English text has two Georgian ones: looked up by `key` */
const char *tr_as(const char *key, const char *en);
