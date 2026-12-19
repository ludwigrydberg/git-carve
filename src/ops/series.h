/* SPDX-License-Identifier: MIT */
#ifndef CARVE_SERIES_H
#define CARVE_SERIES_H

#include "base/git.h"
#include "read/diff.h"
#include "change/patch.h"

/*
 * Operations on older commits of a series. They all run a non-interactive
 * "git rebase -i" and keep their state in $GIT_DIR/carve. A stop at a
 * conflict can then be continued or aborted later, from the CLI or the
 * TUI.
 */

enum series_op {
	OP_NONE,
	OP_FIXUP,
	OP_DEFER,
	OP_MOVE,
	OP_SQUASH,
	OP_DROP_COMMIT,
	OP_MOVE_COMMIT,
};

struct series_state {
	enum series_op op;
	char *target; /* commit being changed */
	char *subject;
	bool rebasing;	     /* a rebase is in progress */
	int conflicts;	     /* unmerged paths */
	bool foreign_rebase; /* a rebase we did not start */
};

int series_state_load(struct repo *r, struct series_state *st);
void series_state_release(struct series_state *st);
/* "FIXUP-TO a1b2c3d "subject": 2 conflicted files" and the like. */
void series_status_line(const struct series_state *st, struct strbuf *out);

/* Give up the fixup-to, defer or squash in progress (op_abort). */
int series_abort(struct repo *r);
#define NOTHING_TO_ABORT_MSG "nothing in progress to give up"
/* The subject of commit, or "" when it has none. */
char *series_subject(struct repo *r, const char *commit);

#endif
