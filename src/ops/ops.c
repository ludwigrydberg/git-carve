// SPDX-License-Identifier: MIT
/* Continue and abort, as the operation in progress does them. */
#include "ops/ops.h"
#include "ops/move.h"
#include "ops/series.h"
#include "ops/fixup.h"
#include "ops/defer.h"
#include "shared/rebase.h"

static int series_continue(struct repo *r)
{
	struct series_state st;
	bool squash;
	int rc;

	series_state_load(r, &st);
	if (st.op == OP_NONE) {
		series_state_release(&st);
		return repo_err(r, "nothing in progress to continue");
	}
	if (st.conflicts) {
		series_state_release(&st);
		return repo_err(r, "resolve the conflicts and stage the "
				   "result first");
	}
	if (st.op == OP_DEFER) {
		series_state_release(&st);
		return defer_run(r);
	}
	squash = st.op == OP_SQUASH;
	series_state_release(&st);
	if (!rebase_in_progress(r))
		return fixup_finish(r);
	rc = rebase_continue(r);
	if (rc < 0)
		return -1;
	if (rc == 1)
		return rebase_stopped(r, squash ? "the squash" :
						  "moving the change");
	return fixup_finish(r);
}

int op_continue(struct repo *r)
{
	if (move_in_progress(r))
		return move_continue(r);
	return series_continue(r);
}

int op_abort(struct repo *r)
{
	if (move_in_progress(r))
		return move_abort(r);
	return series_abort(r);
}
