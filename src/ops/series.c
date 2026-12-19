// SPDX-License-Identifier: MIT
/*
 * What fixup-to, defer and squash share, their state and giving them up.
 * Their rebases are "git rebase -i" with a scripted sequence editor
 * (rebase.c), and user configuration and hooks apply as usual. Message
 * editors are suppressed with GIT_EDITOR=true.
 */
#include "ops/series.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "shared/opstate.h"
#include "shared/rebase.h"
#include "base/catfile.h"
#include "base/revs.h"

char *series_subject(struct repo *r, const char *commit)
{
	char *s = repo_commit_subject(r, commit);

	return s ? s : xstrdup("");
}

int series_state_load(struct repo *r, struct series_state *st)
{
	char *op;

	carve_refs_migrate(r);
	op = state_str(r, "op");
	memset(st, 0, sizeof(*st));
	st->rebasing = rebase_in_progress(r);
	st->conflicts = st->rebasing ? count_conflicts(r) : 0;
	if (op && !strcmp(op, "fixup"))
		st->op = OP_FIXUP;
	else if (op && !strcmp(op, "defer"))
		st->op = OP_DEFER;
	else if (op && !strcmp(op, "move"))
		st->op = OP_MOVE;
	else if (op && !strcmp(op, "squash"))
		st->op = OP_SQUASH;
	else if (op && !strcmp(op, "drop-commit"))
		st->op = OP_DROP_COMMIT;
	else if (op && !strcmp(op, "move-commit"))
		st->op = OP_MOVE_COMMIT;
	free(op);
	if (st->op != OP_NONE) {
		st->target = state_str(r, "target");
		st->subject =
			series_subject(r, st->target ? st->target : "HEAD");
	} else if (foreign_rebase(r)) {
		st->foreign_rebase = true;
	}
	return 0;
}

void series_state_release(struct series_state *st)
{
	free(st->target);
	free(st->subject);
	memset(st, 0, sizeof(*st));
}

void series_status_line(const struct series_state *st, struct strbuf *out)
{
	if (st->foreign_rebase) {
		sb_adds(out, "REBASE in progress (not started by git carve): "
			     "finish it with git rebase --continue / --abort");
		return;
	}
	if (st->op == OP_NONE)
		return;
	sb_addf(out, "%s %.7s \"%s\"",
		st->op == OP_FIXUP	 ? "FIXUP-TO" :
		st->op == OP_MOVE	 ? "MOVE" :
		st->op == OP_SQUASH	 ? "SQUASH" :
		st->op == OP_DROP_COMMIT ? "DROP" :
		st->op == OP_MOVE_COMMIT ? "MOVE COMMIT" :
					   "DEFER",
		st->target ? st->target : "?", st->subject ? st->subject : "");
	if (st->conflicts)
		sb_addf(out,
			" \xe2\x80\x94 %d conflicted file%s: resolve, "
			"stage",
			st->conflicts, st->conflicts == 1 ? "" : "s");
	else if (st->rebasing)
		sb_adds(out, " \xe2\x80\x94 stopped");
}

int series_abort(struct repo *r)
{
	char *cached = NULL, *fix = NULL, *head = NULL, *tip = NULL,
	     *rollback = NULL;
	struct series_state st;
	int rc = 0;

	series_state_load(r, &st);
	if (st.op == OP_NONE) {
		series_state_release(&st);
		return repo_err(r, NOTHING_TO_ABORT_MSG);
	}
	if (st.rebasing && rebase_abort(r))
		rc = -1;
	if (!rc && st.op == OP_DEFER && !st.rebasing) {
		/* the target was HEAD, no rebase, just go back */
		tip = state_str(r, "tip");
		if (tip && git_quiet(r, "reset", "-q", "--hard", tip, NULL))
			rc = -1;
		free(tip);
		tip = NULL;
	}
	if (!rc && (st.op == OP_FIXUP || st.op == OP_SQUASH ||
		    st.op == OP_DROP_COMMIT || st.op == OP_MOVE_COMMIT)) {
		/*
		 * Back to the original tip (dropping a fixup commit made on
		 * top of it), with the change unstaged in the work tree, or
		 * staged again if it was staged to begin with.
		 */
		fix = state_str(r, "fixup");
		tip = state_str(r, "tip");
		cached = state_str(r, "cached");
		head = repo_rev(r, "HEAD");
		rollback = state_str(r, "rollback");
		if (rollback && tip) {
			/* a rollback after the rebase that did not get through */
			if (git_quiet(r, "reset", "-q", "--hard", tip, NULL))
				rc = -1;
		} else if (fix && head && !strcmp(fix, head) && tip) {
			git_quiet(r, "reset", "-q", "--soft", tip, NULL);
		}
		if (!rc && restore_worktree(r, cached && !strcmp(cached, "1")))
			rc = -1;
	}
	if (!rc)
		state_remove(r);
	free(cached);
	free(fix);
	free(head);
	free(tip);
	free(rollback);
	series_state_release(&st);
	return rc;
}
