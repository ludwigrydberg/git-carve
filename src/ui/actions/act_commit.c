// SPDX-License-Identifier: MIT
/* Commits, splits, fixups, squash, absorb and undo, and the message. */
#include "ui/actions/act_commit.h"
#include "ui/ui_int.h"
#include "ui/state.h"
#include "ui/sview.h"
#include "ui/term.h"
#include "ops/absorb.h"
#include "shared/message.h"
#include "ops/ops.h"
#include "shared/opstate.h"
#include "shared/rebase.h"
#include "ops/undo.h"
#include "base/config.h"
#include "base/catfile.h"
#include "base/revs.h"
#include "ops/fixup.h"
#include "ops/squash.h"
#include "read/selection.h"
#include "ui/actions/act_stage.h"
#include "ui/msg.h"
#include "ui/nav.h"
#include "ui/paint.h"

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

void act_split(void)
{
	struct strbuf ids = STRBUF_INIT;
	char q[512];
	char *head;

	if (ui.split.active) {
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
			head = commit_line(c, true);
			snprintf(q, sizeof(q),
				 "Split %s (the commits above it "
				 "are replayed when it is finished)? [y/N] ",
				 head ? head : c);
			free(head);
			if (!confirm(q)) {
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
	head = commit_line("HEAD", true);
	snprintf(q, sizeof(q), "Split HEAD %s? [y/N] ", head ? head : "(none)");
	free(head);
	if (!confirm(q))
		return;
	if (split_start(ui.r, NULL)) {
		msg_repo_err();
		return;
	}
	set_msg(false, "HEAD's changes are unstaged now: stage and commit "
		       "them piece by piece, then {finish} to finish");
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
	char q[768];
	int rc;

	if (!ui.split.active) {
		set_msg(true, "no split in progress");
		return;
	}
	snprintf(q, sizeof(q), "Abort the split and restore %.7s? [y/N] ",
		 ui.split.orig);
	if (!confirm(q))
		return;
	rc = split_abort(ui.r, false);
	if (rc) {
		bool forget = strstr(sb_str(&ui.r->err), "forgets");

		if (!strstr(sb_str(&ui.r->err), "--force")) {
			msg_repo_err();
			return;
		}
		/*
		 * when the rebase moved on, forget the split, else changes
		 * are in the way
		 */
		snprintf(q, sizeof(q), "%s \xe2\x80\x94 %s? [y/N] ",
			 ui.r->err.buf, forget ? "forget it" : "discard them");
		sb_reset(&ui.r->err);
		if (!confirm(q))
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

/* t moves the selection, or what is staged, into an older commit. */
void act_fixup(void)
{
	struct dpane *dp = active_dp();
	bool was_clean = true;
	char *c, *subj = NULL;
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
		if (!mark_rows(dp, a, b)) {
			set_msg(true, "no changed line here");
			return;
		}
	} else if (!ui.path) {
		set_msg(true, "no file selected");
		return;
	}
	if (ui.split.active) {
		/* the one commit a change can go into during a split */
		char q[300], *s = commit_line("HEAD", false);

		snprintf(q, sizeof(q),
			 "Move it into %.200s, the commit below "
			 "the split? [y/N] ",
			 s ? s : "HEAD");
		free(s);
		c = confirm(q) ? repo_rev(ui.r, "HEAD") : NULL;
	} else {
		c = pick_commit_sel("Move the change into which commit?",
				    "HEAD", NULL, true);
	}
	if (!c)
		return;
	if (was_clean) {
		if (dp) {
			if (prepare_unstaged())
				goto err;
			if (apply_selection(ui.r, dp->fd, PATCH_STAGE))
				goto err;
		} else if (is_rename_entry(false) ?
				   /* always both halves of a rename */
				   prepare_unstaged() ||
					   stage_file(ui.r, ui.path) :
				   stage_file(ui.r, ui.path)) {
			goto err;
		}
	}
	/* the id changes when the commit is rewritten, the subject stays */
	subj = repo_commit_subject(ui.r, c);
	rc = fixup_to(ui.r, c, was_clean);
	if (rc < 0)
		goto err;
	if (rc == 1)
		msg_repo_err();
	else
		set_msg(false, "moved into \"%s\"", subj ? subj : c);
	show_warnings();
	if (dp)
		dp->ranging = false;
	free(c);
	free(subj);
	reload();
	return;
err:
	msg_repo_err();
	free(c);
	free(subj);
	reload();
}

/*
 * b in the f and t pickers blames the lines of the change in the diff of
 * the file shown. With something staged that is all of the file's staged
 * change, since it all goes. Else it is the lines selected in the Unstaged
 * pane, which f and t marked, or the whole file's change from the Files
 * pane.
 */
int blame_suggest(struct blame_count **v, size_t *n, int *total)
{
	struct dpane *dp = staged_any() ? &ui.dp[1] : &ui.dp[0];

	if (ui.path_commit || dp->commit)
		return repo_err(ui.r, "the lines of a commit: not blamed");
	if (!dp->fd || dp->too_big)
		return repo_err(ui.r, "the diff of %s is not loaded",
				ui.path ? ui.path : "the file");
	if (dp != active_dp() || dp == &ui.dp[1])
		sel_clear(dp->fd);
	return blame_change(ui.r, dp->fd, v, n, total);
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
		if (dp == &ui.dp[0] && dp->fd && !dp->too_big &&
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
	if (lines ? prepare_unstaged() ||
			    apply_selection(ui.r, dp->fd, PATCH_STAGE) :
	    file  ? (is_rename_entry(false) && prepare_unstaged()) ||
			     stage_file(ui.r, ui.path) :
		    0) {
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
	struct squash_plan p;
	char q[512], *subj;
	int rc;

	if (ui.split.active || ui.series.op != OP_NONE) {
		set_msg(true, OP_BUSY_MSG);
		return;
	}
	if (squash_plan(ui.r, ui.sv.own ? ui.sv.base : NULL, &p)) {
		msg_repo_err();
		return;
	}
	subj = repo_commit_subject(ui.r, p.c[p.first].id);
	snprintf(q, sizeof(q),
		 "Squash %d fixup%s into %d commit%s, from "
		 "%.7s \"%.80s\" up%s? [y/N] ",
		 p.nfix, p.nfix == 1 ? "" : "s", p.ntargets,
		 p.ntargets == 1 ? "" : "s", p.c[p.first].id, subj ? subj : "",
		 p.left.len ? " (some have no commit in the "
			      "series: they stay)" :
			      "");
	free(subj);
	if (!confirm(q)) {
		set_msg(false, "not squashed");
		squash_plan_release(&p);
		return;
	}
	rc = squash_run(ui.r, &p);
	if (rc)
		msg_repo_err();
	else
		set_msg(false, "squashed %d fixup%s into %d commit%s", p.nfix,
			p.nfix == 1 ? "" : "s", p.ntargets,
			p.ntargets == 1 ? "" : "s");
	show_warnings();
	squash_plan_release(&p);
	reload();
}

static void act_series_continue(void)
{
	int rc = op_continue(ui.r);

	if (rc < 0 || rc == 1)
		msg_repo_err();
	else
		set_msg(false, "done");
	show_warnings();
	reload();
}

void act_series_abort(void)
{
	if (!confirm("Abort and restore the series as it was? [y/N] "))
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
	int rc;

	rc = undo_last(ui.r, false, &done);

	if (rc && strstr(sb_str(&ui.r->err), "--force")) {
		const char *why = sb_str(&ui.r->err);
		const char *hint = strstr(why, " (use --force");
		char q[200];

		/* without the CLI hint */
		snprintf(q, sizeof(q), "%.*s. Undo anyway? [y/N] ",
			 (int)(hint && hint - why < 150 ? hint - why : 150),
			 why);
		if (confirm(q)) {
			rc = undo_last(ui.r, true, &done);
		} else {
			set_msg(false, "not undone");
			return;
		}
	}
	if (rc)
		msg_repo_err();
	else
		set_msg(false, "undid %s", done.buf);
	/* a line or file of the file shown was staged or unstaged, that file */
	if (!rc && ui.path && undid_index_of(sb_str(&done), ui.path))
		reload_path(ui.path);
	else
		reload();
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
	k = confirm_list(title, lines, nl, "absorb", paint_absorb) ? 0 : -1;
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
	int rc;

	if (!path) {
		msg_repo_err();
		return;
	}
	if (fresh && (commit_template(ui.r, ui.signoff, &t) ||
		      draft_write(ui.r, t.buf, t.len))) {
		msg_repo_err();
		goto out;
	}
	suspend_curses();
	rc = run_editor(ui.r, path, 0);
	resume_curses();
	if (rc)
		msg_repo_err();
	load_draft();
	message_strip(sb_str(&ui.draft), commit_comment_char(ui.r), &m);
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
