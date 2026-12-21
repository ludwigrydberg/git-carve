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
/* When the series has no commit to move into. */
#define NO_SERIES_TARGET_MSG \
	"no commit to move into: all of HEAD's history is published"
/*
 * A commit of the series chosen from a list for t, as pick_commit_sel
 * with blame: only those the Series pane shows above its end, where it
 * shows HEAD's series and has loaded all of it (no git), else HEAD's
 * history. NULL with a message when the series has none.
 */
char *pick_series_commit(const char *title);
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
/*
 * pick_list where keys[i] chooses line i at once, as foot in the footer
 * says. Up, down, j, k and the keys bound to moving move, Esc and q
 * cancel, and other keys do nothing. Returns the index, or -1.
 */
long pick_keyed(const char *title, const char *foot, char *const *lines,
		size_t n, const int *keys);
bool confirm_list(const char *title, char *const *lines, size_t n,
		  const char *verb, line_paint_fn paint);
/* The action of key c in an overlay. A prefix (g of gg) reads its sequence. */
enum action overlay_action(int c);

#endif
