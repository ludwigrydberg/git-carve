// SPDX-License-Identifier: MIT
/* The Series pane, showing its commits and changing them. */
#include "ui/actions/act_series.h"
#include "ui/ui_int.h"
#include "ui/draw.h"
#include "ui/state.h"
#include "ui/sview.h"
#include "ui/term.h"
#include "change/index.h"
#include "ops/move.h"
#include "base/catfile.h"
#include "ui/actions/act_stage.h"
#include "ui/actions/act_edit.h"
#include "ui/msg.h"
#include "ui/nav.h"
#include "ui/dpload.h"
#include "ui/paint.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Show text (a range-diff, say) in the overlay, to read and close. */
static void show_text(const char *title, const char *text, line_paint_fn paint)
{
	size_t n = 0, alloc = 0, len, i;
	const char *pos, *end, *l;
	char **lines = NULL;

	if (!text)
		return;
	pos = text;
	end = text + strlen(text);

	while ((l = next_line(&pos, end, &len))) {
		ALLOC_GROW(lines, n + 1, alloc);
		lines[n++] = xstrndup(l, len);
	}
	if (n)
		view_lines_paint(title, lines, n, paint);
	for (i = 0; i < n; i++)
		free(lines[i]);
	free(lines);
}

/*
 * The selected changed lines of dp (range, marks or the cursor line) as a
 * selection such as "o12,n12". False with a message when there are none.
 */
static bool sel_spec(struct dpane *dp, struct strbuf *spec)
{
	size_t a, b, h, j;

	row_range(dp, &a, &b);
	if (!mark_rows(dp, a, b)) {
		set_msg(true, "no changed line here");
		return false;
	}
	for (h = 0; h < dp->fd->nhunks; h++) {
		for (j = 0; j < dp->fd->hunks[h].nlines; j++) {
			const struct dline *d = &dp->fd->hunks[h].lines[j];

			if (!d->sel || d->op == ' ')
				continue;
			sb_addf(spec, "%s%c%d", spec->len ? "," : "",
				d->op == '-' ? 'o' : 'n',
				d->op == '-' ? d->old_no : d->new_no);
		}
	}
	return true;
}

/* D shows the commit shown, if one is, else HEAD. */
void act_show_commit(void)
{
	struct strbuf out = STRBUF_INIT, title = STRBUF_INIT;
	const char *c = ui.ccommit ? ui.ccommit : "HEAD";
	char *s = commit_line(c, false);

	if (!s) {
		set_msg(true, "no commit yet");
		return;
	}
	if (commit_show(ui.r, c, &out)) {
		msg_repo_err();
	} else {
		sb_addf(&title, "%s", s);
		show_text(title.buf, out.buf, paint_show);
	}
	free(s);
	sb_release(&out);
	sb_release(&title);
}

/*
 * Show row of the Series pane (the work tree, or a commit): once the
 * cursor settles, as a file of the Files pane is (holding J does not load
 * every commit passed).
 */
void sv_select(long row)
{
	size_t n;

	if (row < 0)
		row = 0;
	sv_grow((size_t)row);
	n = sv_rows();
	if (!n)
		return;
	if ((size_t)row >= n)
		row = (long)n - 1;
	if ((size_t)row == ui.sv.sel)
		return;
	ui.sv.sel = (size_t)row;
	ui.sv.follow = false; /* chosen */
	ui.sv.stale = true;
	diffs_stale();
}

/* J and K show the next (older) or previous commit of the Series pane. */
static void browse_move(int dir)
{
	size_t before = ui.sv.sel;

	sv_select((long)ui.sv.sel + dir);
	if (ui.sv.sel == before)
		set_msg(false, dir > 0	 ? "the oldest commit" :
			       ui.sv.own ? "the work tree: at the top" :
					   "the tip: at the top");
}

/*
 * Enter in the Series pane shows the commit (or the work tree) and its
 * files.
 */
void series_goto(void)
{
	if (ui.sv.stale) {
		ui.sv.stale = false;
		reload();
	}
	ui.active = P_FILES;
}

/* J shows the older commit of the Series pane, below. */
void act_next_commit(void)
{
	browse_move(1);
}

/* K shows the newer commit, above. */
void act_prev_commit(void)
{
	browse_move(-1);
}

/* gd loads the diff of the selected file, although it is big or skipped. */
void act_load_diff(void)
{
	if (!ui.path) {
		set_msg(true, "no file selected");
		return;
	}
	free(ui.force_path);
	ui.force_path = xstrdup(ui.path);
	free(ui.stopped_path);
	ui.stopped_path = NULL;
	diffs_stale();
	diffs_load();
}

/* The commit shown can be changed from here. */
static bool commit_ops_ok(void)
{
	if (!ui.ccommit)
		return false;
	if (ui.split.active || ui.series.op != OP_NONE) {
		set_msg(true, "finish ({finish}) or abort ({abort}) what is in "
			      "progress first");
		return false;
	}
	return true;
}

/*
 * Run a move. The editor, for a new commit's message or a new message,
 * gets the terminal. A conflict asks whether to resolve it now or give the
 * change up.
 */
static void run_move(const struct move_req *req, bool editor, struct dpane *dp)
{
	struct strbuf msg = STRBUF_INIT;
	int rc;

	if (editor)
		suspend_curses();
	rc = move_lines(ui.r, req, &msg);
	if (editor)
		resume_curses();
	if (rc == 1) {
		reload();
		draw();
		if (confirm("The change conflicts with a later commit. Resolve "
			    "it now? (n: give it up, nothing changes) [y/N] ")) {
			set_msg(true, "resolve the conflict, stage it, then "
				      "{finish} goes on ({abort} gives up)");
		} else if (move_abort(ui.r)) {
			msg_repo_err();
		} else {
			set_msg(false, "given up: nothing changed");
		}
	} else if (rc) {
		msg_repo_err();
	} else {
		set_msg(false, "%s", msg.buf);
	}
	show_warnings();
	if (dp)
		dp->ranging = false;
	sb_release(&msg);
	reload();
}

/*
 * A change to the commit shown. Its selected lines (in the Files pane, the
 * file) are taken out, dropped, or moved into dest. A conflict asks
 * whether to resolve it now or give the change up.
 */
static void commit_move(enum move_how how, const char *commit, const char *dest)
{
	struct dpane *dp = ui.active == P_FILES ? NULL : active_dp();
	bool editor = how == MOVE_NEW || how == MOVE_REWORD;
	struct strbuf spec = STRBUF_INIT;
	struct commit_opts co = { 0 };
	struct move_req req = { 0 };

	if (how != MOVE_REWORD && !commit_ops_ok())
		goto out;
	if (how != MOVE_REWORD) {
		if (!ui.path_commit) {
			set_msg(true, "select lines of the commit's diff, or "
				      "its file in the Files pane");
			goto out;
		}
		if (commit_from(ui.path)) {
			set_msg(true,
				"%s is a rename in this commit: split it "
				"({split-older}) to move the rename",
				ui.path);
			goto out;
		}
		if (dp && (!dp->fd || !fdiff_line_ops(dp->fd, NULL)))
			dp = NULL; /* binary or a mode change only, the whole file */
		if (dp && !sel_spec(dp, &spec))
			goto out;
	}
	req.how = how;
	req.commit = commit;
	req.path = ui.path;
	req.sel = spec.len ? spec.buf : NULL;
	req.dest = dest;
	co.quiet = true;
	co.signoff = ui.signoff;
	req.co = &co;
	run_move(&req, editor, dp);
out:
	sb_release(&spec);
}

/*
 * Space or Enter on the commit's lines takes them out of it into the work
 * tree.
 */
void act_commit_out(void)
{
	commit_move(MOVE_OUT, ui.ccommit, NULL);
}

/* d on the commit's lines takes them out of it and of the work tree. */
void act_commit_drop(void)
{
	struct dpane *dp = ui.active == P_FILES ? NULL : active_dp();
	struct strbuf spec = STRBUF_INIT;
	char q[300];

	if (!commit_ops_ok())
		return;
	if (dp && dp->fd && fdiff_line_ops(dp->fd, NULL) && dp->nmarked == 0 &&
	    !dp->ranging)
		snprintf(q, sizeof(q),
			 "Drop the line from the commit (and "
			 "the work tree)? ({undo} undoes it) [y/N] ");
	else
		snprintf(
			q, sizeof(q),
			"Drop the selected lines (or the file) "
			"from the commit and the work tree? ({undo} undoes it) "
			"[y/N] ");
	sb_release(&spec);
	if (!confirm(q)) {
		set_msg(false, "not dropped");
		return;
	}
	commit_move(MOVE_DROP, ui.ccommit, NULL);
}

/*
 * f on the commit's lines moves them into another commit of the series, or
 * into a new commit in one of the gaps between them.
 */
void act_commit_move_to(void)
{
	const struct sview *s = &ui.sv;
	size_t n = 0, cur = 0, k, cap;
	char *dest = NULL;
	char **lines;
	bool *gap;
	long pick;

	if (!commit_ops_ok() || !ui.path_commit)
		return;
	/* every commit of the range, not just those the pane has shown */
	sv_load_range();
	cap = 2 * s->n + 2;
	lines = xcalloc(cap, sizeof(*lines));
	gap = xcalloc(cap, sizeof(*gap));
	/* a gap above every commit, for a new commit after the one below */
	for (k = 0; k <= s->n; k++) {
		struct strbuf l = STRBUF_INIT;
		char lab[32];

		if (k == 0)
			sb_adds(&l, "   -- a new commit on top --");
		else
			sb_addf(&l, "   -- a new commit before %.*s --",
				(int)strcspn(s->lines[k - 1], " "),
				s->lines[k - 1]);
		gap[n] = true;
		lines[n++] = sb_detach(&l);
		if (k == s->n)
			break;
		sv_label(k, lab, sizeof(lab));
		sb_addf(&l, "%c %-5s %s",
			!strcmp(s->ids[k], ui.ccommit) ? '*' : ' ', lab,
			s->lines[k]);
		if (!strcmp(s->ids[k], ui.ccommit))
			cur = n;
		lines[n++] = sb_detach(&l);
	}
	pick = pick_list("Move the lines into which commit? (a -- line: a new "
			 "commit there)",
			 lines, n, cur, NULL);
	if (pick >= 0) {
		/* the row's commit, for a gap the commit below it */
		size_t row = (size_t)pick, c = 0, i;

		for (i = 0; i < row; i++)
			c += !gap[i];
		if (!gap[row] || c < s->n) {
			dest = xstrdup(s->ids[c]);
		} else {
			/* below the last loaded one, after its parent */
			struct strbuf spec = STRBUF_INIT;

			sb_addf(&spec, "%s^", s->ids[s->n - 1]);
			dest = repo_rev(ui.r, spec.buf);
			sb_release(&spec);
		}
		if (!dest)
			set_msg(true, "no commit below that one");
		else if (!gap[row] && !strcmp(dest, ui.ccommit))
			set_msg(false, "the lines are in that commit already");
		else
			commit_move(gap[row] ? MOVE_NEW : MOVE_INTO, ui.ccommit,
				    dest);
	}
	for (k = 0; k < n; k++)
		free(lines[k]);
	free(lines);
	free(gap);
	free(dest);
}

/* r opens the message of the commit shown (or HEAD's) in the editor. */
void act_reword(void)
{
	char *head;

	if (ui.ccommit) {
		if (commit_ops_ok())
			commit_move(MOVE_REWORD, ui.ccommit, NULL);
		return;
	}
	head = repo_rev(ui.r, "HEAD");
	if (!head)
		set_msg(true, "no commit yet");
	else
		commit_move(MOVE_REWORD, head, NULL);
	free(head);
}

/* e on the commit's lines edits them as the commit has them. */
void act_commit_edit(void)
{
	struct strbuf spec = STRBUF_INIT, blob = STRBUF_INIT,
		      text = STRBUF_INIT, content = STRBUF_INIT;
	struct region rg = { 0, 0, STRBUF_INIT };
	struct dpane *dp = active_dp();
	struct move_req req = { 0 };

	if (!commit_ops_ok())
		return;
	if (!dp || !dp->commit || !dp->fd || !fdiff_line_ops(dp->fd, NULL)) {
		set_msg(false, "{edit} on a commit: select lines of its diff");
		return;
	}
	if (!sel_spec(dp, &spec))
		goto out;
	if (commit_region(ui.r, ui.ccommit, ui.path, spec.buf, &rg, &blob)) {
		msg_repo_err();
		goto out;
	}
	if (edit_text(base_name(ui.path), rg.text.buf, rg.text.len, &text))
		goto out;
	if (text.len == rg.text.len &&
	    !memcmp(sb_str(&text), sb_str(&rg.text), text.len)) {
		set_msg(false, "nothing changed");
		goto out;
	}
	splice_lines(sb_str(&blob), blob.len, rg.start, rg.count, sb_str(&text),
		     text.len, &content);
	req.how = MOVE_EDIT;
	req.commit = ui.ccommit;
	req.path = ui.path;
	req.content = sb_str(&content);
	req.len = content.len;
	run_move(&req, false, dp);
out:
	region_release(&rg);
	sb_release(&spec);
	sb_release(&blob);
	sb_release(&text);
	sb_release(&content);
}
