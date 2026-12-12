// SPDX-License-Identifier: MIT
/*
 * The end of an older commit's split: the commits above it replay on the
 * split, and must keep their trees. The split stays on record until they
 * are checked, so that a stop, a difference or a kill leaves finish and
 * abort to the user.
 */
#include "ops/splitreplay.h"
#include "read/status.h"
#include "shared/opstate.h"
#include "shared/rebase.h"
#include "shared/treecheck.h"
#include "base/spawn.h"
#include "base/testpoint.h"

#include <stdlib.h>
#include <string.h>

/* Whether the split is done and the commits above it are being replayed. */
bool split_replaying(struct repo *r)
{
	char *p = state_str(r, "phase");
	bool yes = p && !strcmp(p, "replay");

	free(p);
	return yes;
}

/* The commits the split made, up to end, into out. */
void split_made(struct repo *r, const char *end, struct strbuf *out)
{
	struct strbuf base = STRBUF_INIT, range = STRBUF_INIT;

	state_read(r, "base", &base);
	sb_rtrim(&base);
	if (base.len)
		sb_addf(&range, "%s..%s", base.buf, end);
	else
		sb_adds(&range, end);
	git_out(r, out, "rev-list", "--reverse", range.buf, NULL);
	sb_release(&base);
	sb_release(&range);
}

/* The split's tree equals the original one, so they apply cleanly (I7). */
int split_replay(struct repo *r, struct strbuf *out)
{
	struct strbuf old = STRBUF_INIT, range = STRBUF_INIT,
		      from = STRBUF_INIT;
	int rc = -1;

	state_read(r, "descendants", &old);
	state_read(r, "split-head", &from);
	sb_rtrim(&from);
	/* before the end removes the state it reads */
	if (out && from.len)
		split_made(r, from.buf, out);
	test_point("split:replay");
	if (rebase_in_progress(r)) {
		if (count_conflicts(r) > 0) {
			repo_err(r, RESOLVE_FIRST_MSG);
			goto out;
		}
		if (rebase_continue(r)) {
			/* repo_err empties r->err before it reads its arguments */
			char *why =
				xstrdup(r->err.len ? r->err.buf : "conflict");

			repo_err(r,
				 "the split is done, but replaying the "
				 "commits above it stopped, which should not "
				 "happen: %s. Resolve it and {finish}, or "
				 "{abort} goes back to the series before it",
				 why);
			free(why);
			goto out;
		}
	}
	test_point("split:replayed");
	sb_addf(&range, "%s..HEAD", sb_str(&from));
	if (replay_ok(r, sb_str(&old), range.buf))
		goto out;
	if (git_ref_delete(r, SPLIT_REF, false))
		goto out;
	state_remove(r);
	rc = 0;
out:
	sb_release(&old);
	sb_release(&range);
	sb_release(&from);
	return rc;
}

/*
 * Abort once the split is done and the commits above it replay or are
 * replayed: back to the series as it was before the split, by git rebase
 * --abort while the rebase runs, else to the tip it started from.
 */
int split_replay_abort(struct repo *r, bool force)
{
	char *tip = state_str(r, "tip"), *again = state_str(r, "rollback");
	struct strbuf what = STRBUF_INIT;
	int rc = -1;

	if (!tip) {
		repo_err(r, "the split's state is damaged");
		goto out;
	}
	/* a second try after a kill finds the tree as that one left it */
	if (!again && !force && !rebase_in_progress(r) &&
	    !tree_is_clean(r, &what)) {
		repo_err(r,
			 "uncommitted changes in %s; use --force to "
			 "discard them",
			 what.buf);
		goto out;
	}
	if (state_str_set(r, "rollback", "1"))
		goto out;
	if (rebase_in_progress(r) ?
		    rebase_abort(r) :
		    git_quiet(r, "reset", "-q", "--hard", tip, NULL))
		goto out;
	test_point("split:abort-replay");
	if (git_ref_delete(r, SPLIT_REF, false))
		goto out;
	state_remove(r);
	rc = 0;
out:
	free(tip);
	free(again);
	sb_release(&what);
	return rc;
}
