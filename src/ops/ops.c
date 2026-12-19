// SPDX-License-Identifier: MIT
/*
 * Continue and abort, as the operation in progress does them. The
 * operations that a rebase drives are in one table, found by the "op"
 * state they write. A split is not in it: continue and abort finish
 * and give it up when no other operation is in progress.
 */
#include "ops/ops.h"
#include "shared/publish.h"
#include "ops/move.h"
#include "ops/series.h"
#include "ops/fixup.h"
#include "ops/defer.h"
#include "ops/split.h"
#include "shared/opstate.h"
#include "shared/rebase.h"
#include "shared/treecheck.h"
#include "base/catfile.h"

#include <stdlib.h>
#include <string.h>

/*
 * An operation a rebase drives. name is what it writes to the "op" state.
 * cont goes on after the user resolved a conflict, and abort gives it up.
 */
struct op_kind {
	const char *name;
	int (*cont)(struct repo *r);
	int (*abort)(struct repo *r);
};

/* A rebase that stopped at conflicts goes on only once they are resolved. */
static int conflicts_left(struct repo *r)
{
	if (rebase_in_progress(r) && count_conflicts(r) > 0)
		return repo_err(r, RESOLVE_FIRST_MSG);
	return 0;
}

/*
 * fixup-to and squash go on with the rebase they stopped in, and what is
 * the stop of the next conflict for the message.
 */
static int rebase_continue_as(struct repo *r, const char *what)
{
	int rc;

	if (conflicts_left(r))
		return -1;
	if (!rebase_in_progress(r))
		return fixup_finish(r);
	rc = rebase_continue(r);
	if (rc < 0)
		return -1;
	if (rc == 1)
		return rebase_stopped(r, what);
	return fixup_finish(r);
}

static int fixup_continue(struct repo *r)
{
	return rebase_continue_as(r, "moving the change");
}

static int squash_continue(struct repo *r)
{
	return rebase_continue_as(r, "the squash");
}

static int drop_commit_continue(struct repo *r)
{
	return rebase_continue_as(r, "the drop");
}

static int move_commit_continue(struct repo *r)
{
	return rebase_continue_as(r, "the move of the commit");
}

static int defer_continue(struct repo *r)
{
	if (conflicts_left(r))
		return -1;
	return defer_run(r);
}

static const struct op_kind op_kinds[] = {
	{ "fixup", fixup_continue, series_abort },
	{ "squash", squash_continue, series_abort },
	{ "defer", defer_continue, series_abort },
	{ "move", move_continue, move_abort },
	{ "drop-commit", drop_commit_continue, series_abort },
	{ "move-commit", move_commit_continue, series_abort },
};

/* Whether a split is in progress. */
static bool split_active(struct repo *r)
{
	char *orig = repo_rev(r, SPLIT_REF "^{commit}");
	bool yes = orig;

	free(orig);
	return yes;
}

/* The operation in progress by its "op" state, or NULL for none. */
static const struct op_kind *op_current(struct repo *r)
{
	const struct op_kind *k = NULL;
	char *op;
	size_t i;

	carve_refs_migrate(r);
	op = state_str(r, "op");
	for (i = 0; op && i < ARRAY_SIZE(op_kinds); i++)
		if (!strcmp(op, op_kinds[i].name))
			k = &op_kinds[i];
	free(op);
	return k;
}

void op_status_line(struct repo *r, struct strbuf *out)
{
	struct series_state st;
	struct split_state sp;

	split_state_load(r, &sp);
	if (sp.active) {
		split_status_line(&sp, out);
	} else {
		series_state_load(r, &st);
		series_status_line(&st, out);
		series_state_release(&st);
	}
	split_state_release(&sp);
}

const char *op_status_keys(struct repo *r)
{
	const char *keys = NULL;
	struct series_state st;
	struct split_state sp;

	split_state_load(r, &sp);
	if (sp.active) {
		keys = SPLIT_KEYS;
	} else {
		series_state_load(r, &st);
		if (st.op != OP_NONE && !st.foreign_rebase)
			keys = OP_KEYS;
		series_state_release(&st);
	}
	split_state_release(&sp);
	return keys;
}

int op_continue(struct repo *r)
{
	const struct op_kind *k = op_current(r);

	if (!k && split_active(r))
		return split_finish(r, NULL);
	if (!k)
		return repo_err(r, "nothing in progress to continue");
	/* refs fetched since it began */
	if (rebase_refuse_published(r))
		return -1;
	return k->cont(r);
}

int op_continue_keep(struct repo *r)
{
	if (keep_result(r))
		return -1;
	return op_continue(r);
}

int op_abort(struct repo *r)
{
	const struct op_kind *k = op_current(r);

	if (!k && split_active(r))
		return split_abort(r, false);
	if (!k)
		return repo_err(r, NOTHING_TO_ABORT_MSG);
	return k->abort(r);
}
