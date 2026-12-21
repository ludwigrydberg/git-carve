/* SPDX-License-Identifier: MIT */
#ifndef CARVE_DIALOG_H
#define CARVE_DIALOG_H

#include "ui/ui_int.h"

/*
 * A question framed in the middle of the screen. head is the question,
 * wrapped, and rows what it is about, cut at the frame and painted by
 * paint (NULL for plain). foot names the answer keys, foot_short where
 * foot does not fit.
 */
struct dialog {
	const char *title, *head, *foot, *foot_short;
	char *const *rows;
	size_t nrows;
	line_paint_fn paint;
	/* the first line scrolled, set by the keys */
	size_t top;
	/* set by draw_dialog: the most top can be and the lines it shows */
	size_t last, page;
};

/*
 * d over the screen. False, with nothing drawn, where the screen cannot
 * hold its question and its answer keys.
 */
bool draw_dialog(struct dialog *d);

#endif
