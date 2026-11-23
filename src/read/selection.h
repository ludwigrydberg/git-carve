/* SPDX-License-Identifier: MIT */
#ifndef CARVE_SELECTION_H
#define CARVE_SELECTION_H

#include "read/diff.h"

/* Selecting lines of a diff. */

/*
 * Consume a side prefix (n, o, new: or old:) at *p and set *old to the
 * side. False if there is none. The TUI's ":" jump uses it too.
 */
bool sel_side(const char **p, bool *old);

/*
 * Selections. A spec is a comma separated list of items "n<N>" or
 * "n<A>-<B>" for new-side line numbers and "o<N>" or "o<A>-<B>" for the
 * old side. "new:" and "old:" are long forms of the prefixes. A single
 * number selects exactly that line. A range selects every change line
 * whose number lies in it. A removed line counts as sitting at the
 * new-side number of the line after it, and an added line at the old-side
 * number of the line before it, which takes both halves of a change.
 * Returns the number of selected change lines, or -1 with a message in
 * *err.
 */
int sel_apply(struct fdiff *fd, const char *spec, struct strbuf *err);

/* sel_apply, also marking the context rows in the ranges when ctx is set. */
int sel_apply_ex(struct fdiff *fd, const char *spec, bool ctx,
		 struct strbuf *err);

void sel_clear(struct fdiff *fd);

size_t sel_count(const struct fdiff *fd);

#endif
