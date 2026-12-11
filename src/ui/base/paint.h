/* SPDX-License-Identifier: MIT */
#ifndef CARVE_PAINT_H
#define CARVE_PAINT_H

#include "ui/ui_int.h"

/* Painting the lines of text windows. */
size_t paint_show(char *const *lines, size_t n, size_t i, struct span *sp,
		  size_t max);
size_t paint_hit(char *const *lines, size_t n, size_t i, struct span *sp,
		 size_t max);
size_t paint_absorb(char *const *lines, size_t n, size_t i, struct span *sp,
		    size_t max);
/*
 * Before D shows lines with paint_show: which are a diff's, drawn with
 * their tab stops after the + or - column, gl's marks and whitespace
 * errors. paint_show_done frees that after.
 */
void paint_show_scan(char *const *lines, size_t n);
void paint_show_done(void);
/*
 * Line k of lines at (y, x) in at most maxw columns, the parts paint
 * returns in their attributes and the rest plain.
 */
void draw_painted(int y, int x, int maxw, char *const *lines, size_t n,
		  size_t k, line_paint_fn paint);

#endif
