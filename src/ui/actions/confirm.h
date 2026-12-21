/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CONFIRM_H
#define CARVE_CONFIRM_H

#include "base/util.h"
#include "ui/ui_int.h"

/*
 * The questions before a rewrite of history or a loss of work, in one
 * framed dialog. Only y or Y says yes. n, N, Esc and Enter say no, the
 * movement keys scroll and any other key waits on. No key reaches the
 * pane under it.
 */
bool confirm(const char *question);
/* After an action whose question the screen could not hold. */
#define DIALOG_SMALL_MSG                                         \
	"the question does not fit: nothing was done; make the " \
	"terminal larger and try again"
/* confirm with a question of ops/ask.h, which it releases (guard.h). */
bool ask_yes(struct strbuf *q);
/*
 * The question over rows to read, each painted by paint (NULL for
 * plain). Checked as ask_yes is.
 */
bool confirm_list(const char *question, char *const *rows, size_t n,
		  line_paint_fn paint);
/*
 * A choice in the same dialog: the key of answers pressed, or 0 for Esc
 * or Enter. foot names the keys and foot_short where it does not fit.
 */
int ask_choice(const char *question, const char *answers, const char *foot,
	       const char *foot_short);

#endif
