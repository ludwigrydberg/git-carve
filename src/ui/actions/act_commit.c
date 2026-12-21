// SPDX-License-Identifier: MIT
/* Commits, splits, fixups, squash, absorb and undo, and the message. */
#include "ui/view/dview.h"
#include "ui/actions/confirm.h"
#include "ui/actions/act_commit.h"
#include "ui/ui_int.h"
#include "shared/treecheck.h"
#include "ui/view/state.h"
#include "ui/view/sview.h"
#include "ui/base/term.h"
#include "ops/absorb.h"
#include "shared/message.h"
#include "ops/ops.h"
#include "ops/ask.h"
#include "shared/opstate.h"
#include "shared/rebase.h"
#include "ops/undo.h"
#include "base/config.h"
#include "base/catfile.h"
#include "base/revs.h"
#include "ops/fixup.h"
#include "change/txn.h"
#include "ops/squash.h"
#include "ui/actions/act_stage.h"
#include "ui/base/msg.h"
#include "ui/actions/nav.h"
#include "ui/base/paint.h"
#include "ui/view/focus.h"
#include "ui/actions/overlay.h"
#include "ui/actions/rewrite.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void act_commit(bool amend)
{
	/*
	 * the TUI says what happened, and git's summary would stay on the
	 * terminal
	 */
	struct commit_opts o = { .amend = amend,
				 .signoff = ui.signoff,
				 .quiet = true,
				 .no_status = ui.nfs > NO_STATUS_FILES };

	if (!amend && !staged_any()) {
		set_msg(true, "nothing staged to commit");
		return;
	}
	if (amend && !ask_amend(REWRITE_AMEND))
		return;
	suspend_curses();
	/* a message written in the message pane is committed with it */
	if (!amend && ui.draft.len ? commit_draft(ui.r, &o) :
				     carve_commit(ui.r, &o))
		msg_repo_err();
	else
		set_msg(false, amend ? "amended HEAD" : "committed");
	resume_curses();
	/* a commit leaves the untracked files as they were */
	ui.skip_scan = true;
	/*
	 * and the work tree's side of the tracked ones, but not after an
	 * amend, which changed HEAD's tree under them
	 */
	ui.after_commit = !amend;
	reload();
}

/*
 * A HEAD that a check stopped at waits for you: kept only with y at its
 * question. Returns 0 to go on (none waits, or kept), else -1 and said.
 */
static int keep_asked(void)
{
	struct strbuf q = STRBUF_INIT, t = STRBUF_INIT;

	if (!ask_keep(ui.r, &q))
		return 0;
	if (!ask_yes(&q)) {
		if (ui.guard.refused)
			return -1;
		keys_subst(&ui.keys, KEEP_DECLINED, &t, false);
		set_msg(false, "%s", t.buf);
		sb_release(&t);
		return -1;
	}
	if (keep_result(ui.r)) {
		msg_repo_err();
		return -1;
	}
	return 0;
}

void act_split(void)
{
	struct strbuf ids = STRBUF_INIT, ask = STRBUF_INIT;

	if (ui.split.active) {
		if (keep_asked()) {
			reload();
			return;
		}
		if (split_finish(ui.r, &ids)) {
			msg_repo_err();
		} else {
			size_t n = count_lines(ids.buf, ids.len);
			bool rebase = foreign_rebase(ui.r);

			set_msg(false, "split finished: %zu commit%s%s", n,
				n == 1 ? "" : "s",
				rebase ? "; your rebase goes on with git "
					 "rebase --continue" :
					 "");
		}
		sb_release(&ids);
		reload();
		return;
	}
	/*
	 * refused before asking, since a split needs a clean tree (the
	 * core checks again, against the tree as it is then)
	 */
	if (tracked_clean_now() == 0) {
		set_msg(true, DIRTY_TREE_MSG);
		return;
	}
	/* an older commit shown in the Series pane is the one split */
	if (ui.ccommit && !head_shown() && ui.series.op == OP_NONE) {
		char *c = xstrdup(ui.ccommit);

		{
			ask_split(ui.r, c, ui.head_abbrev, &ask);
			if (!ask_yes(&ask)) {
				free(c);
				return;
			}
			if (split_start(ui.r, c))
				msg_repo_err();
			show_warnings();
			reload();
		}
		free(c);
		return;
	}
	ask_split(ui.r, NULL, ui.head_abbrev, &ask);
	if (!ask_yes(&ask))
		return;
	if (split_start(ui.r, NULL)) {
		msg_repo_err();
		return;
	}
	set_msg(false, SPLIT_STARTED_MSG);
	ui.after_split = true;
	show_warnings();
	ui.active = P_FILES;
	ui.fcur = 0;
	free(ui.path);
	ui.path = NULL;
	reload();
}

void act_abort(void)
{
	struct strbuf ask = STRBUF_INIT;
	int rc;

	if (!ui.split.active) {
		set_msg(true, "no split in progress");
		return;
	}
	ask_split_abort(ui.r, &ask);
	if (!ask_yes(&ask))
		return;
	rc = split_abort(ui.r, false);
	if (rc) {
		if (!strstr(sb_str(&ui.r->err), "--force")) {
			msg_repo_err();
			return;
		}
		/*
		 * when the rebase moved on, forget the split, else changes
		 * are in the way
		 */
		ask_split_abort_force(ui.r->err.buf, &ask);
		sb_reset(&ui.r->err);
		if (!ask_yes(&ask))
			return;
		rc = split_abort(ui.r, true);
		if (rc < 0) {
			msg_repo_err();
			return;
		}
	}
	set_msg(false,
		rc ? "split forgotten; nothing else changed" : "split aborted");
	reload();
}

/*
 * The lines to move staged on a clean index, in a kept transaction that
 * a failed move takes back, and only onto the index the screen showed:
 * what another git staged meanwhile would go into the commit with them,
 * so that takes them back and declines.
 */
static int stage_checked(struct dpane *dp)
{
	struct index_copy clean = INDEX_COPY_INIT;
	int rc = index_save(ui.r, &clean);

	ui.r->txn_keep = true;
	if (!rc)
		rc = stage_here(dp);
	if (!rc && txn_check_staged(ui.r, &clean)) {
		ui.declined = true;
		rc = -1;
	}
	index_copy_release(&clean);
	return rc;
}

/* t moves the selection, or what is staged, into an older commit. */
void act_fixup(void)
{
	struct strbuf scope = STRBUF_INIT, t = STRBUF_INIT;
	struct dpane *dp = active_dp();
	bool was_clean = true;
	char *c, *subj = NULL;
	size_t lines = 0;
	int rc;

	if (ui.series.op != OP_NONE ||
	    (ui.split.active && ui.split.commits_made)) {
		set_msg(true,
			ui.split.active ?
				"while splitting, {fixup-to} moves a change into the commit "
				"below the split, before the first commit" :
				OP_BUSY_MSG);
		return;
	}
	if (dp == &ui.dp[1] || (!dp && ui.fcur < ui.nitems &&
				ui.items[ui.fcur].sec == SEC_STAGED)) {
		if (!staged_any()) {
			set_msg(true, "nothing staged");
			return;
		}
		was_clean = false;
	} else if (staged_any()) {
		set_msg(true, "the index already has staged changes; commit "
			      "them, or use {fixup-to} in the Staged pane to "
			      "move them");
		return;
	} else if (dp && (!dp->fd || !fdiff_line_ops(dp->fd, NULL))) {
		set_msg(false, "{fixup-to}: select changed lines first");
		return;
	} else if (dp) {
		size_t a, b;

		row_range(dp, &a, &b);
		lines = mark_rows(dp, a, b);
		if (!lines) {
			set_msg(true, "no changed line here");
			return;
		}
	} else if (!ui.path) {
		set_msg(true, "no file selected");
		return;
	}
	/* what moves, in the list, the question and the result */
	move_scope(&scope, !was_clean, lines, !lines, ui.path, 1);
	if (ui.split.active) {
		/* the one commit a change can go into during a split */
		struct strbuf ask = STRBUF_INIT;

		ask_split_fixup(ui.r, ui.head_abbrev, &ask);
		c = ask_yes(&ask) ? repo_rev(ui.r, "HEAD") : NULL;
	} else {
		sb_addf(&t, "Move %s into which commit?", scope.buf);
		c = pick_series_commit(t.buf);
		sb_reset(&t);
		sb_addf(&t, "Move %s into", scope.buf);
	}
	if (!c || (!ui.split.active &&
		   !ask_rewrite(t.buf, (const char *const *)&c, 1))) {
		free(c);
		sb_release(&scope);
		sb_release(&t);
		return;
	}
	if (was_clean && stage_checked(dp))
		goto err;
	/* the id changes when the commit is rewritten, the subject stays */
	subj = repo_commit_subject(ui.r, c);
	/* the undo entry says it as the result does, also at a stop */
	sb_addf(&ui.r->undo_what, "%s into \"%s\"", scope.buf, subj ? subj : c);
	rc = fixup_to(ui.r, c, was_clean);
	repo_txn_unkeep(ui.r);
	if (rc < 0)
		goto err;
	if (rc == 1)
		msg_repo_err();
	else
		set_msg(false, "moved %s into \"%s\"", scope.buf,
			subj ? subj : c);
	show_warnings();
	if (dp)
		dp->ranging = false;
	free(c);
	free(subj);
	sb_release(&scope);
	sb_release(&t);
	reload();
	return;
err:
	repo_txn_unkeep(ui.r);
	msg_repo_err();
	free(c);
	free(subj);
	sb_release(&scope);
	sb_release(&t);
	reload();
}

/*
 * f makes a fixup! commit for a commit chosen from a list, starting at the
 * one shown in the Series pane. It takes what is staged, else the selected
 * lines (the file in the Files pane), staged once the commit is chosen. F
 * makes an amend! commit with its message in the editor, with what is
 * staged only. Nothing is rewritten, squashing comes later.
 */
void act_fixup_commit(bool amend)
{
	struct fixup_opts o = { .amend = amend, .quiet = true };
	bool lines = false, file = false;
	struct dpane *dp = active_dp();
	char *c, *subj;
	int rc;

	if (ui.split.active || ui.series.op != OP_NONE) {
		set_msg(true, OP_BUSY_MSG);
		return;
	}
	if (!amend && !staged_any()) {
		if (dp && dp == &ui.dp[0] && dp->fd && !dp->too_big &&
		    fdiff_line_ops(dp->fd, NULL)) {
			size_t a, b;

			row_range(dp, &a, &b);
			if (!mark_rows(dp, a, b)) {
				set_msg(true, "no changed line here");
				return;
			}
			lines = true;
		} else if (!dp && ui.active == P_FILES && ui.path &&
			   !ui.path_staged && !ui.path_commit) {
			file = true;
		} else {
			set_msg(true, "nothing staged: select changed lines, "
				      "or stage them first");
			return;
		}
	}
	c = pick_commit_sel(amend ? "An amend! commit (a new message) for "
				    "which commit?" :
				    "A fixup! commit for which commit?",
			    "HEAD", ui.ccommit, !amend || staged_any());
	if (!c)
		return;
	/* the index before the staging, which a failed fixup takes back */
	ui.r->txn_keep = lines || file;
	if ((lines || file) && stage_here(lines ? dp : NULL)) {
		repo_txn_unkeep(ui.r);
		msg_repo_err();
		free(c);
		reload();
		return;
	}
	subj = repo_commit_subject(ui.r, c);
	o.was_clean = lines || file;
	if (amend)
		suspend_curses();
	rc = fixup_commit(ui.r, c, &o);
	repo_txn_unkeep(ui.r);
	if (amend)
		resume_curses();
	if (rc) {
		msg_repo_err();
	} else {
		set_msg(false, "%s commit for \"%s\" made",
			amend ? "amend!" : "fixup!", subj ? subj : c);
	}
	if (dp)
		dp->ranging = false;
	free(c);
	free(subj);
	ui.skip_scan = true;
	reload();
}

/*
 * S squashes the fixups of the series (the Series pane's, when its tip is
 * HEAD) into their commits, after saying what it does.
 */
void act_squash(void)
{
	struct strbuf ask = STRBUF_INIT;
	struct squash_plan p;
	int rc;

	if (ui.split.active || ui.series.op != OP_NONE) {
		set_msg(true, OP_BUSY_MSG);
		return;
	}
	if (squash_plan(ui.r, ui.sv.own ? ui.sv.base : NULL, &p)) {
		msg_repo_err();
		return;
	}
	ask_squash(ui.r, &p, &ask);
	if (!ask_yes(&ask)) {
		set_msg(false, "not squashed");
		squash_plan_release(&p);
		return;
	}
	rc = squash_run(ui.r, &p);
	if (rc) {
		msg_repo_err();
	} else {
		struct strbuf done = STRBUF_INIT;

		squash_summary(&p, &done);
		set_msg(false, "%s", done.buf);
		sb_release(&done);
	}
	show_warnings();
	squash_plan_release(&p);
	reload();
}

static void act_series_continue(void)
{
	int rc;

	if (keep_asked()) {
		reload();
		return;
	}
	rc = op_continue(ui.r);

	if (rc < 0 || rc == 1)
		msg_repo_err();
	else
		set_msg(false, "done");
	show_warnings();
	reload();
}

void act_series_abort(void)
{
	if (!confirm(ASK_SERIES_ABORT))
		return;
	if (op_abort(ui.r))
		msg_repo_err();
	else
		set_msg(false, "aborted");
	reload();
}

/* Whether done ("op what") undid an index-only command on path. */
static bool undid_index_of(const char *done, const char *path)
{
	static const char *const ops[] = { "stage ",	  "unstage ",
					   "stage-file ", "unstage-file ",
					   "set-staged ", NULL };
	size_t i;

	for (i = 0; ops[i]; i++)
		if (starts_with(done, ops[i]))
			return !strcmp(done + strlen(ops[i]), path);
	return false;
}

/* u reverts the newest undo entry, and offers to force when things moved on. */
void act_undo(void)
{
	struct strbuf done = STRBUF_INIT;
	struct dview_mark mark;
	int rc;

	dview_mark(active_dp(), &mark);
	rc = undo_last(ui.r, false, &done);

	if (rc && strstr(sb_str(&ui.r->err), "--force")) {
		struct strbuf ask = STRBUF_INIT;

		ask_undo_force(sb_str(&ui.r->err), &ask);
		if (ask_yes(&ask)) {
			rc = undo_last(ui.r, true, &done);
		} else {
			set_msg(false, "not undone");
			dview_mark_free(&mark);
			return;
		}
	}
	if (rc) {
		msg_repo_err();
	} else {
		struct strbuf said = STRBUF_INIT;

		undo_words(sb_str(&done), &said);
		set_msg(false, "undid %s", said.buf);
		sb_release(&said);
	}
	/* a line or file of the file shown was staged or unstaged, that file */
	if (!rc && ui.path && undid_index_of(sb_str(&done), ui.path))
		reload_path(ui.path);
	else
		reload();
	/* the cursor on what the undo brought back, in the file shown */
	dview_to_change(&mark);
	sb_release(&done);
}

/*
 * ga absorbs. It shows the plan first (every change block, where it goes
 * or why it stays), and Enter does it. The series comes from
 * series_revs().
 */
void act_absorb(void)
{
	size_t n, i, nl = 0, len, targets = 0;
	struct strbuf plan = STRBUF_INIT;
	const char *pos, *end, *l;
	char title[200], **lines;
	struct absorb_hunk *v;
	int moved, rc;
	long k;

	if (ui.split.active || ui.series.op != OP_NONE) {
		set_msg(true, OP_BUSY_MSG);
		return;
	}
	if (absorb_plan(ui.r, NULL, &v, &n)) {
		msg_repo_err();
		return;
	}
	for (i = 0; i < n; i++)
		targets += v[i].target != NULL;
	absorb_describe(ui.r, v, n, &plan);
	if (!targets) {
		set_msg(true, n ? "nothing to absorb: no change block has one "
				  "clear commit" :
				  "nothing to absorb");
		sb_release(&plan);
		absorb_plan_free(v, n);
		return;
	}
	lines = xcalloc(n + 1, sizeof(*lines));
	pos = sb_str(&plan);
	end = pos + plan.len;
	while ((l = next_line(&pos, end, &len)) && nl < n)
		lines[nl++] = xstrndup(l, len);
	snprintf(title, sizeof(title), "Absorb %zu of %zu change blocks?",
		 targets, n);
	k = confirm_list(title, lines, nl, paint_absorb) ? 0 : -1;
	for (i = 0; i < nl; i++)
		free(lines[i]);
	free(lines);
	sb_release(&plan);
	if (k < 0) {
		set_msg(false, "not absorbed");
		absorb_plan_free(v, n);
		return;
	}
	/* the plan just shown, nothing changed after it */
	rc = absorb_apply_plan(ui.r, NULL, v, n, &moved);
	absorb_plan_free(v, n);
	/* failed, or stopped at a conflict, and the core says which */
	if (rc)
		msg_repo_err();
	else
		set_msg(false, "absorbed %d change block%s", moved,
			moved == 1 ? "" : "s");
	show_warnings();
	reload();
}

/* ZZ finishes what is in progress, whatever it is. */
void act_finish(void)
{
	if (ui.split.active)
		act_split(); /* the finish of a split */
	else if (ui.series.op != OP_NONE)
		act_series_continue();
	else
		set_msg(true, "nothing in progress to finish");
}

/*
 * e in the message pane opens the message in your editor. Without one it
 * starts from what c would start the editor with. Left as it was, or with
 * nothing but comments, there is no message.
 */
void act_message_edit(void)
{
	const char *path = repo_git_path(ui.r, DRAFT_FILE);
	struct strbuf t = STRBUF_INIT, m = STRBUF_INIT;
	bool fresh = !ui.draft.len;
	char cc;
	int rc;

	if (!path) {
		msg_repo_err();
		return;
	}
	if (fresh && (commit_template(ui.r, ui.signoff, &t, &cc) ||
		      draft_write(ui.r, t.buf, t.len) ||
		      draft_set_comment_char(ui.r, cc))) {
		msg_repo_err();
		goto out;
	}
	suspend_curses();
	rc = run_editor(ui.r, path, 0);
	resume_curses();
	if (rc)
		msg_repo_err();
	load_draft();
	message_strip(sb_str(&ui.draft), ui.draft_cc, &m);
	if (!m.len || (fresh && ui.draft.len == t.len &&
		       !memcmp(sb_str(&ui.draft), sb_str(&t), t.len))) {
		draft_remove(ui.r);
		load_draft();
		set_msg(false, "no message written");
	} else if (!rc) {
		set_msg(false, "message kept: {commit} commits with it");
	}
out:
	sb_release(&t);
	sb_release(&m);
}
