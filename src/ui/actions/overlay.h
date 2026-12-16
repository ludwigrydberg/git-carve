/* SPDX-License-Identifier: MIT */
#ifndef CARVE_OVERLAY_H
#define CARVE_OVERLAY_H

#include "ui/ui_int.h"

/* Prompts and overlays. */

bool prompt(const char *label, char *buf, size_t sz);
bool prompt_live(const char *label, char *buf, size_t sz,
		 void (*changed)(const char *text));
char *pick_commit_sel(const char *title, const char *rev, const char *sel,
		      bool blame);
void view_lines_paint(const char *title, char *const *lines, size_t n,
		      line_paint_fn paint);
/*
 * A choice among lines, each painted by paint or plain for NULL. Returns
 * its index, or -1.
 */
long pick_list(const char *title, char *const *lines, size_t n, size_t cur,
	       line_paint_fn paint);
/*
 * pick_list with / to type a filter (smart case, as the Files filter), the
 * list then shows only the lines matching it, and the last line always
 * with keep_last. Returns the chosen index into lines, or -1.
 */
long pick_filtered(const char *title, char *const *lines, size_t n,
		   bool keep_last);
bool confirm_list(const char *title, char *const *lines, size_t n,
		  const char *verb, line_paint_fn paint);
/* The action of key c in an overlay. A prefix (g of gg) reads its sequence. */
enum action overlay_action(int c);

#endif
