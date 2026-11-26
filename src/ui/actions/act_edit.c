// SPDX-License-Identifier: MIT
/* Changing the work tree, in the editor or by discarding, resolving, removing. */
#include "base/carvelock.h"
#include "ui/actions/act_edit.h"
#include "ui/ui_int.h"
#include "ui/view/state.h"
#include "ui/base/term.h"
#include "change/conflict.h"
#include "change/subst.h"
#include "ops/undo.h"
#include "base/config.h"
#include "read/diffload.h"
#include "read/linemap.h"
#include "ui/actions/act_stage.h"
#include "ui/base/msg.h"
#include "ui/actions/nav.h"
#include "ui/view/conflictview.h"
#include "ui/view/scan.h"
#include "ui/view/focus.h"
#include "ui/view/filestat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int edit_text(const char *name, const char *text, size_t len,
	      struct strbuf *out)
{
	struct strbuf file = STRBUF_INIT, dir = STRBUF_INIT;
	const char *tmp = getenv("TMPDIR");
	int rc = -1;

	/* $TMPDIR as git uses it, else /tmp */
	sb_addf(&dir, "%s/git-carve.XXXXXX", tmp && *tmp ? tmp : "/tmp");
	if (!mkdtemp(dir.buf)) {
		set_msg(true, "cannot make a temporary directory: %s",
			strerror(errno));
		sb_release(&dir);
		return -1;
	}
	sb_addf(&file, "%s/%s", dir.buf, name);
	if (write_file(file.buf, text ? text : "", len)) {
		set_msg(true, "cannot write %s", file.buf);
		goto out;
	}
	suspend_curses();
	rc = run_editor(ui.r, file.buf, 0);
	resume_curses();
	if (rc) {
		msg_repo_err();
		goto out;
	}
	rc = read_file(file.buf, out);
	if (rc)
		set_msg(true, "cannot read back %s", file.buf);
out:
	unlink(file.buf);
	rmdir(dir.buf);
	sb_release(&file);
	sb_release(&dir);
	return rc;
}

const char *base_name(const char *path)
{
	const char *b = strrchr(path, '/');

	return b ? b + 1 : path;
}

static int cursor_line(const struct dpane *dp)
{
	size_t i;

	if (!dp || !dp->fd)
		return 0;
	for (i = dp->cur; i < dp->nrows; i++) {
		const struct row *rw = &dp->rows[i];

		if (rw->kind == R_LINE &&
		    dp->fd->hunks[rw->h].lines[rw->j].new_no)
			return dp->fd->hunks[rw->h].lines[rw->j].new_no;
		if (rw->kind == R_HUNK)
			return dp->fd->hunks[rw->h].new_start;
	}
	return 0;
}

void act_open_file(void)
{
	const struct dpane *dp = active_dp();
	int line = cursor_line(dp);

	if (!ui.path) {
		set_msg(true, "no file selected");
		return;
	}
	if (!path_in_worktree(ui.path)) {
		set_msg(false, "%s is not in the work tree%s", ui.path,
			ui.path_commit ? " (the commit deletes it)" : "");
		return;
	}
	suspend_curses();
	if (run_editor(ui.r, ui.path, line))
		msg_repo_err();
	resume_curses();
	reload();
}

/* The work-tree line of row i of dp, or 0 when it has none. */
static int row_worktree_line(const struct dpane *dp, size_t i)
{
	const struct row *rw = &dp->rows[i];
	const struct dline *d;

	if (rw->kind != R_LINE)
		return 0;
	d = &dp->fd->hunks[rw->h].lines[rw->j];
	if (!d->new_no)
		return 0; /* a removed line is not in the file */
	/* for the commit shown, where that line is now */
	if (dp->commit && ui.ccommit) {
		int l = worktree_line(ui.r, ui.ccommit, ui.path, d->new_no);

		return l > 0 ? l : 0;
	}
	return d->new_no;
}

void act_substitute(const char *expr)
{
	size_t n = 0, alloc = 0, a, b, i;
	struct strbuf err = STRBUF_INIT;
	struct dpane *dp = active_dp();
	struct line_range *rg = NULL;
	struct undo_state ub = { 0 };
	bool whole = *expr == '%';
	bool locked = false;
	struct subst s;
	const char *p;
	int changed;

	if (!ui.path) {
		set_msg(true, ":s works on a file: select one first");
		return;
	}
	if (subst_parse(whole ? expr + 1 : expr, &s, &err)) {
		set_msg(true, "%s", err.buf);
		sb_release(&err);
		return;
	}
	if (!whole) {
		if (!dp || dp->cached || !dp->fd) {
			set_msg(true,
				":s changes the work tree: use it in the "
				"Unstaged pane or the commit's diff (:%%s "
				"for the whole file)");
			goto out;
		}
		row_range(dp, &a, &b);
		for (i = 0; i < dp->nrows; i++) {
			const struct row *rw = &dp->rows[i];
			bool want;
			int l;

			want = dp->nmarked ? rw->marked : i >= a && i <= b;

			/* a hunk header alone stands for its lines */
			if (!dp->nmarked && a == b && rw->kind == R_HUNK &&
			    i == a) {
				size_t k;

				for (k = i + 1; k < dp->nrows &&
						dp->rows[k].kind == R_LINE;
				     k++) {
					l = row_worktree_line(dp, k);
					if (!l)
						continue;
					ALLOC_GROW(rg, n + 1, alloc);
					rg[n].from = rg[n].to = l;
					n++;
				}
				break;
			}
			if (!want || !(l = row_worktree_line(dp, i)))
				continue;
			ALLOC_GROW(rg, n + 1, alloc);
			rg[n].from = rg[n].to = l;
			n++;
		}
		if (!n) {
			set_msg(true, "no line of the work tree selected");
			goto out;
		}
	}
	if (carve_lock(ui.r, op_table[OPER_SUBSTITUTE].name)) {
		msg_repo_err();
		goto out;
	}
	locked = true;
	undo_begin(ui.r, &ub, op_table[OPER_SUBSTITUTE].name);
	p = ui.path;
	if (undo_capture_files(ui.r, &ub, &p, 1, true)) {
		msg_repo_err();
		undo_state_release(&ub);
		goto out;
	}
	changed = subst_file(ui.r, ui.path, rg, n, &s);
	if (changed < 0) {
		msg_repo_err();
		undo_state_release(&ub);
		goto out;
	}
	if (!changed) {
		undo_state_release(&ub);
		set_miss("no match in the %s", whole  ? "file" :
					       n == 1 ? "line" :
							"lines");
		goto out;
	}
	undo_end(ui.r, &ub, op_table[OPER_SUBSTITUTE].name, ui.path);
	set_msg(false, "replaced in %d line%s of %s ({undo} undoes it)",
		changed, changed == 1 ? "" : "s", ui.path);
	if (dp)
		dp->ranging = false;
	reload();
out:
	if (locked)
		carve_unlock(ui.r);
	free(rg);
	subst_free(&s);
	sb_release(&err);
}

/*
 * Discard the selection of fd, or all of path for NULL, keeping a split's
 * target.
 */
static int take_out(const char *path, const struct fdiff *fd)
{
	struct split_take t;

	if (split_take_begin(ui.r, path, &t))
		return -1;
	if (fd ? discard_selection(ui.r, fd) : discard_file(ui.r, path)) {
		split_take_release(&t);
		return -1;
	}
	return split_take_end(ui.r, &t);
}

/* Whole-file discard of the selected file, after asking. */
static void discard_whole(void)
{
	const struct file_status *f = cur_fs();
	char q[600];
	char *from;

	from = f && f->from_y ? xstrdup(f->from_y) : NULL;

	if (from)
		snprintf(q, sizeof(q),
			 "Discard the rename %.200s -> %.200s? "
			 "(the new file is deleted, the old one back; u "
			 "undoes it) [y/N] ",
			 from, ui.path);
	else
		snprintf(q, sizeof(q),
			 "Discard all unstaged changes of "
			 "%.200s%s? ({undo} undoes it) [y/N] ",
			 ui.path,
			 ui.path_untracked ?
				 " (an untracked file: it is deleted)" :
				 "");
	if (!confirm(q)) {
		set_msg(false, "not discarded");
		free(from);
		return;
	}
	if (take_out(ui.path, NULL) || (from && take_out(from, NULL)))
		msg_repo_err();
	else
		set_msg(false, "discarded the changes of %s", ui.path);
	free(from);
	reload();
}

/*
 * d throws unstaged changes away, the selected lines in the Unstaged pane
 * or the whole file in the Files pane (Unstaged section).
 */
void act_discard(void)
{
	struct dpane *dp = active_dp();
	size_t a, b, n;
	char q[200];

	if (!ui.path) {
		set_msg(true, "no file selected");
		return;
	}
	if (dp == &ui.dp[1] || (!dp && ui.path_staged)) {
		set_msg(true,
			"discard works on unstaged changes (Unstaged pane "
			"or section); unstage first");
		return;
	}
	if (dp && !dp->fd && dp->cancelled) {
		set_msg(false, "the diff is not loaded: {load-diff} loads it");
		return;
	}
	if (!dp || dp->too_big || ui.path_untracked ||
	    (is_rename_entry(false) && !dp->fd) ||
	    (dp->fd && !fdiff_line_ops(dp->fd, NULL))) {
		discard_whole();
		return;
	}
	if (!dp->fd) {
		set_msg(true, "nothing to discard");
		return;
	}
	row_range(dp, &a, &b);
	n = mark_rows(dp, a, b);
	if (!n) {
		set_msg(true, "no changed line here");
		return;
	}
	snprintf(q, sizeof(q),
		 "Discard %zu changed line%s from the work tree? "
		 "({undo} undoes it) [y/N] ",
		 n, n == 1 ? "" : "s");
	if (!confirm(q)) {
		set_msg(false, "not discarded");
		return;
	}
	if (take_out(ui.path, dp->fd))
		msg_repo_err();
	else
		set_msg(false, "discarded %zu line%s", n, n == 1 ? "" : "s");
	dp->ranging = false;
	/* lines of one file, and in a split its target changes too */
	if (ui.split.active)
		reload();
	else
		reload_path(ui.path);
}

/*
 * O and T resolve a conflict by taking our or their side, for the one
 * under the cursor in the Unstaged pane or the whole file after asking.
 */
void act_resolve(bool theirs)
{
	const char *side = theirs ? "theirs" : "ours";
	size_t nc = 0, num = 0, total = 0;
	struct dpane *dp = active_dp();
	struct undo_state ub;
	int n = 0, rc;

	if (!ui.path || ui.fcur >= ui.nitems ||
	    !ui.fs[ui.items[ui.fcur].fi].unmerged) {
		set_msg(false,
			"{take-ours} / {take-theirs} resolve conflicted (U) files");
		return;
	}
	if (dp == &ui.dp[0] && dp->nrows && dp->rows[dp->cur].kind == R_NOTE)
		n = (int)dp->rows[dp->cur].h;
	if (!n) {
		char q[300];

		snprintf(q, sizeof(q),
			 "Take %s for all of %.200s? Resolutions "
			 "already made in it are lost [y/N] ",
			 side, ui.path);
		if (!confirm(q)) {
			set_msg(false, "not resolved");
			return;
		}
	}
	if (n) {
		size_t i;

		for (i = 0; i < dp->nrows; i++)
			nc += dp->rows[i].kind == R_NOTE &&
			      dp->rows[i].j == CROW_HEAD;
		num = conflict_number(ui.path, nc, (size_t)n - 1, &total);
	}
	if (undo_conflict_begin(ui.r, &ub, ui.path)) {
		msg_repo_err();
		return;
	}
	rc = resolve_conflict(ui.r, ui.path, n, theirs);
	undo_conflict_end(ui.r, &ub, ui.path);
	if (rc) {
		msg_repo_err();
	} else if (n) {
		/* numbered as first shown, not as what is left */
		conflict_resolved(ui.path, nc, (size_t)n - 1);
		set_msg(false, "took %s for conflict %zu of %zu in %s", side,
			num, total, ui.path);
	} else {
		set_msg(false, "took %s for %s", side, ui.path);
	}
	reload();
	/* tell the user the file is staged once resolved */
	if (!ui.msg.err && ui.fcur < ui.nitems &&
	    !ui.fs[ui.items[ui.fcur].fi].unmerged && ui.path &&
	    strlen(ui.msg.text) + 30 < sizeof(ui.msg.text)) {
		size_t len = strlen(ui.msg.text);

		snprintf(ui.msg.text + len, sizeof(ui.msg.text) - len,
			 "; resolved and staged");
	}
}

/* R runs git rm on the selected file, after asking. */
void act_remove(void)
{
	char q[300];

	if (ui.active != P_FILES || !ui.path || ui.path_commit) {
		set_msg(false, "R removes a file: select it in the Files pane");
		return;
	}
	if (ui.split.active) {
		set_msg(true, SPLIT_BUSY_MOVE_MSG);
		return;
	}
	if (ui.path_untracked) {
		set_msg(false, "%s is not tracked: d deletes it", ui.path);
		return;
	}
	snprintf(q, sizeof(q),
		 "Delete %.200s and stage its deletion? (u undoes "
		 "it) [y/N] ",
		 ui.path);
	if (!confirm(q)) {
		set_msg(false, "not removed");
		return;
	}
	if (remove_file(ui.r, ui.path))
		msg_repo_err();
	else
		set_msg(false, "removed %s (staged)", ui.path);
	reload();
}

/* gi puts an untracked file into .git/info/exclude and out of the list. */
void act_ignore(void)
{
	struct strbuf pat = STRBUF_INIT;
	char q[400];

	if (!ui.path || ui.path_commit || !ui.path_untracked) {
		set_msg(false, "{ignore} is for untracked files (a tracked "
			       "one: git rm --cached it first)");
		return;
	}
	exclude_pattern(ui.path, &pat);
	snprintf(q, sizeof(q), "Add %.200s to .git/info/exclude? [y/N] ",
		 pat.buf);
	sb_release(&pat);
	if (!confirm(q)) {
		set_msg(false, "not ignored");
		return;
	}
	if (exclude_path(ui.r, ui.path)) {
		msg_repo_err();
		return;
	}
	set_msg(false, "%s is ignored now (.git/info/exclude)", ui.path);
	reload();
	start_scan();
}
