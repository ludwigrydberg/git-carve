/* SPDX-License-Identifier: MIT */
#ifndef CARVE_NAV_H
#define CARVE_NAV_H

#include "ui/ui_int.h"

/* Moving around. */

/* 0 and $ outside a diff pane */
#define LINE_SCROLL_MSG "0 and $ scroll the diff panes"
struct dpane *active_dp(void);
/* A move this far goes to the top or the bottom (gg, G), never further. */
#define TO_END 1000000000L
void move_cursor(long delta);
/* Zoomed, Tab goes to the next pane and stays zoomed. */
void next_pane(int dir);
/* Select Files entry k (a file or a fold row) as moving there would. */
void files_goto(size_t k);
/*
 * Ctrl-E and Ctrl-Y move the view a line down or up, and the cursor stays
 * in view.
 */
void scroll_view(int dir);
/*
 * zt, zz and zb put the cursor line at the top, middle or bottom of the
 * view.
 */
void place_cursor(int where);
/* H, M and L put the cursor on the top, middle or bottom line of the view. */
void screen_cursor(int where);
/* A hunk header, or in an unmerged file's view a conflict's heading. */
bool row_is_hunk(const struct dpane *dp, size_t i);
/* First row of a block of changed lines. */
bool row_starts_change(const struct dpane *dp, size_t i);
/*
 * ] [ ) ( move to the next or previous row that want() accepts. In the
 * Files pane they move one file.
 */
void move_to(int dir, bool (*want)(const struct dpane *, size_t),
	     const char *what);
/*
 * } {: from a diff pane, the next/previous file that has something in
 * this pane (its section of the Files list), landing on its first change.
 */
void move_file(int dir);
/* h and l scroll the line text of the active diff pane sideways. */
void hscroll(int dir);
int page(void);
/*
 * In layout one, the diff shown, 0 for unstaged (or a commit's) and 1 for
 * staged.
 */
int one_side(void);
int pane_after(int pane, int dir);
/* $ scrolls the diff text until the cursor line ends in view. */
void line_end(void);
void sv_select(long row);

#endif
