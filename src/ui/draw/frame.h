/* SPDX-License-Identifier: MIT */
#ifndef CARVE_FRAME_H
#define CARVE_FRAME_H

#include "ui/ui_int.h"

/* What surrounds the panes. */

/*
 * The program's line, without a background to set it apart from the panes'
 * titles. "git-carve <branch> <id> <subject>" (ui.head), with the name in
 * bold, the branch green and the id yellow as git has them.
 */
void draw_header(int w);
/*
 * What the panes show, "work tree" or the commit as the Series pane names
 * it ("HEAD", "~2 below HEAD").
 */
const char *shown_label(void);
/* The upper diff pane's title when it shows a commit, such as "Commit ~2". */
const char *commit_title(void);
/*
 * The frame of a pane with its title in the top line. The active pane's
 * frame is heavy and says where Tab goes next.
 */
void draw_pane_frame(int pane, const char *label, const char *path);
/*
 * The same with the first of n titles, longest first, that fits the
 * frame, else the last cut. A tab in the last marks where it is cut, so
 * that what follows the tab stays whole.
 */
void draw_pane_frame_fit(int pane, const char *const *titles, int n);
/*
 * A thumb on the right line of a pane's frame when the pane shows rows
 * top to top + shown of total. Its length and place say how much there
 * is and where the view is.
 */
void draw_scroll_thumb(int pane, size_t top, size_t shown, size_t total);
void status_text(int w, struct strbuf *out);
/* puts_at() of s with {action} as the key bound to it. */
void puts_keys(int y, int x, int w, const char *s);
/*
 * What s splits where nothing is to stage, as a hint with {split} for the
 * key ("`s` to split HEAD"); false where s splits nothing (an operation
 * in progress, a branch that is not checked out).
 */
bool split_hint(char *buf, size_t size);
bool too_small(void);
/* "Tab: pane Space: stage/unstage ..." with the keys actually bound. */
void status_hint(char *buf, size_t size);
void draw_frame(int y0, int x0, int h, int w);

#endif
