// SPDX-License-Identifier: MIT
/* Staging and unstaging what the cursor or the marks select. */
#include "change/txn.h"
#include "ops/ask.h"
#include "ui/actions/act_stage.h"
#include "ui/actions/confirm.h"
#include "ui/actions/act_squash.h"
#include "ui/ui_int.h"
#include "ui/draw/draw.h"
#include "ui/view/state.h"
#include "ui/base/term.h"
#include "change/rename.h"
#include "read/selection.h"
#include "read/linemap.h"
#include "ui/base/msg.h"
#include "ui/actions/nav.h"
#include "ui/view/items.h"
#include "ui/view/focus.h"
#include "ui/view/filestat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void row_range(const struct dpane *dp, size_t *a, size_t *b)
{
	*a = dp->ranging ? dp->anchor : dp->cur;
	*b = dp->cur;
	if (*a > *b) {
		size_t t = *a;

		*a = *b;
		*b = t;
	}
}

size_t mark_rows(struct dpane *dp, size_t a, size_t b)
{
	size_t i, j, n = 0;

	sel_clear(dp->fd);
	if (dp->nmarked) {
		for (i = 0; i < dp->nrows; i++) {
			const struct row *rw = &dp->rows[i];

			if (!rw->marked)
				continue;
			dp->fd->hunks[rw->h].lines[rw->j].sel = true;
			n++;
		}
		return n;
	}
	for (i = a; i <= b && i < dp->nrows; i++) {
		const struct row *rw = &dp->rows[i];
		struct hunk *h;

		if (rw->kind == R_NOTE)
			continue;
		h = &dp->fd->hunks[rw->h];
		if (rw->kind == R_HUNK) {
			if (a != b)
				continue;
			for (j = 0; j < h->nlines; j++) {
				if (h->lines[j].op == ' ')
					continue;
				h->lines[j].sel = true;
				n++;
			}
			continue;
		}
		if (h->lines[rw->j].op == ' ')
			continue;
		h->lines[rw->j].sel = true;
		n++;
	}
	return n;
}

/*
 * Before a line operation in the Unstaged pane a new file becomes
 * intent-to-add and a work-tree rename gets its move staged. The lines are
 * then ordinary changes of the path in the index.
 */
static int prepare_unstaged(void)
{
	struct file_status *f = cur_fs();

	if (f && f->from_y) {
		if (stage_move(ui.r, f->from_y, ui.path))
			return -1;
		free(f->from_y);
		f->from_y = NULL;
		f->y = 'M';
		return 0;
	}
	return ui.path_untracked ? intent_to_add(ui.r, ui.path) : 0;
}

/* Whether prepare_unstaged has anything to do for the selected path. */
static bool needs_prepare(void)
{
	struct file_status *f = cur_fs();

	return (f && f->from_y) || ui.path_untracked;
}

int stage_here(struct dpane *dp)
{
	struct txn t = TXN_INIT;
	int rc;

	if (txn_begin(ui.r, &t))
		return -1;
	if (dp)
		rc = prepare_unstaged() ||
		     apply_selection(ui.r, dp->fd, PATCH_STAGE);
	else
		/* always both halves of a rename */
		rc = (is_rename_entry(false) && prepare_unstaged()) ||
		     stage_file(ui.r, ui.path);
	if (rc) {
		txn_abort(ui.r, &t);
		return -1;
	}
	return txn_commit(ui.r, &t);
}

/*
 * A file marked intent-to-add (git add -N). Unstaging the whole index
 * would drop the mark, and unstaging all then names the staged paths.
 */
static bool any_intent_to_add(void)
{
	size_t i;

	for (i = 0; i < ui.nfs; i++)
		if (ui.fs[i].x == ' ' && ui.fs[i].y == 'A')
			return true;
	return false;
}

/* Above this many files a whole-section stage or unstage asks first. */

/*
 * Enter or Space on a section's row, or on a v range of files, takes all
 * of them (those the filter shows) in one git. Files with conflicts are
 * left out, since staging one would mark it resolved.
 */
static void act_files_bulk(void)
{
	bool whole = !ui.franging && !(ui.filter && *ui.filter);
	size_t *fi = NULL, n, nf = 0, i, np = 0, conflicts = 0;
	bool untracked = ui.items[ui.fcur].untracked;
	enum sec sec = ui.items[ui.fcur].sec;
	bool stage_tracked = !untracked && !ui.split.active;
	struct strbuf ask = STRBUF_INIT;
	bool staged = sec == SEC_STAGED;
	const char **paths;
	int rc;

	if (ui.franging) {
		size_t a = ui.fanchor < ui.fcur ? ui.fanchor : ui.fcur;
		size_t b = ui.fanchor < ui.fcur ? ui.fcur : ui.fanchor;

		/* the cursor on the next file of the section afterwards */
		ui.stay_in_section = true;
		fi = xcalloc(b - a + 2, sizeof(*fi));
		for (n = 0, i = a; i <= b && i < ui.nitems; i++)
			if (!ui.items[i].header && ui.items[i].sec == sec &&
			    ui.items[i].untracked == untracked)
				fi[n++] = ui.items[i].fi;
	} else {
		n = section_files(sec, untracked, &fi);
	}
	ui.franging = false;
	paths = xcalloc(2 * n + 1, sizeof(*paths));
	for (i = 0; i < n; i++) {
		const struct file_status *f = &ui.fs[fi[i]];
		const char *from;

		from = staged ? f->from_x : f->from_y;

		if (f->unmerged) {
			conflicts++;
			continue;
		}
		nf++;
		if (from || !strchr("MD", f->y))
			stage_tracked = false;
		paths[np++] = f->path;
		/* both halves of a rename */
		if (from)
			paths[np++] = from;
	}
	if (!nf) {
		set_msg(true,
			conflicts ? "only files with conflicts: resolve "
				    "them one by one" :
				    "no files to %s",
			staged ? "unstage" : "stage");
		goto out;
	}
	if (ask_bulk(nf, staged, ui.filter && *ui.filter, &ask) &&
	    !ask_yes(&ask)) {
		set_msg(false, "nothing %s", staged ? "unstaged" : "staged");
		goto out;
	}
	/* git may take seconds here, tell the user first */
	set_msg(false, "%s %zu files...", staged ? "unstaging" : "staging", nf);
	draw();
	if (staged && whole && !conflicts && !any_intent_to_add())
		rc = unstage_all(ui.r);
	else if (staged)
		rc = unstage_files(ui.r, paths, np);
	else if (stage_tracked && np > PATHSPEC_ARGS_MAX)
		rc = stage_tracked_paths(ui.r, paths, np);
	else
		rc = stage_files(ui.r, paths, np);
	if (rc) {
		msg_repo_err();
	} else {
		set_msg(false, "%s %zu files%s ({undo} undoes it)",
			staged ? "unstaged" : "staged", nf,
			conflicts ? "; files with conflicts left out" : "");
	}
	reload();
out:
	free(paths);
	free(fi);
}

void act_file_toggle(bool staged_section)
{
	const struct file_status *f = cur_fs();
	int rc;

	if (ui.franging || item_is_section(ui.fcur)) {
		act_files_bulk();
		return;
	}

	if (!ui.path) {
		set_msg(true, "no file selected");
		return;
	}
	/*
	 * a rename is one entry, the move when staging and both halves
	 * when unstaging
	 */
	if (staged_section && f && f->from_x)
		rc = unstage_move(ui.r, f->from_x, ui.path);
	else if (!staged_section && f && f->from_y)
		rc = stage_move(ui.r, f->from_y, ui.path);
	else
		rc = staged_section ? unstage_file(ui.r, ui.path) :
				      stage_file(ui.r, ui.path);
	if (rc) {
		msg_repo_err();
		return;
	}
	if (!staged_section && f && f->from_y) {
		set_msg(false,
			"staged the move %s -> %s; its edits stay unstaged",
			f->from_y, ui.path);
		reload();
		return;
	}
	set_msg(false, "%s %s", staged_section ? "unstaged" : "staged",
		ui.path);
	/* the next file of the section next, not this one where it went */
	ui.stay_in_section = true;
	/* a rename (two paths) gets the whole reload there */
	reload_path(ui.path);
}

bool is_rename_entry(bool staged)
{
	const struct file_status *f = cur_fs();

	return f && (staged ? f->from_x : f->from_y);
}

/* Row i of dp is a changed line (not context, a hunk header or a note). */
static bool change_row(const struct dpane *dp, size_t i)
{
	const struct row *rw = &dp->rows[i];

	return rw->kind == R_LINE &&
	       dp->fd->hunks[rw->h].lines[rw->j].op != ' ';
}

/*
 * After Space the cursor goes to the first changed line from row from on,
 * else to the last one before it, and the next Space goes on with the next
 * change. A staged + line stays where it was as context, and a - line
 * goes.
 */
static void cursor_to_change(struct dpane *dp, size_t from)
{
	size_t i;

	if (!dp->fd || !dp->nrows)
		return;
	if (from >= dp->nrows)
		from = dp->nrows - 1;
	for (i = from; i < dp->nrows; i++)
		if (change_row(dp, i)) {
			dp->cur = i;
			return;
		}
	for (i = from + 1; i-- > 0;)
		if (change_row(dp, i)) {
			dp->cur = i;
			return;
		}
}

void act_space(void)
{
	struct dpane *dp = active_dp();
	enum patch_dir dir;
	char *was = NULL;
	size_t a, b, n;
	bool moved;

	if (!dp) {
		if (ui.fcur < ui.nitems)
			act_file_toggle(ui.items[ui.fcur].sec == SEC_STAGED);
		return;
	}
	dir = dp == &ui.dp[0] ? PATCH_STAGE : PATCH_UNSTAGE;
	if (!dp->fd && dp->cancelled) {
		set_msg(false, "the diff is not loaded: {load-diff} loads it, "
			       "Enter in Files takes the whole file");
		return;
	}
	if (!dp->fd && (dp->too_big || is_rename_entry(dir == PATCH_UNSTAGE))) {
		act_file_toggle(dir == PATCH_UNSTAGE);
		return;
	}
	if (!dp->fd) {
		set_msg(true, "nothing to %s",
			dir == PATCH_STAGE ? "stage" : "unstage");
		return;
	}
	if (!fdiff_line_ops(dp->fd, NULL)) {
		act_file_toggle(dir == PATCH_UNSTAGE);
		return;
	}
	row_range(dp, &a, &b);
	n = mark_rows(dp, a, b);
	if (!n) {
		set_msg(true, "no changed line here");
		return;
	}
	/* staging a work-tree rename's move changes two paths */
	moved = dir == PATCH_STAGE && is_rename_entry(false);
	/* more than one git: a rename's move or intent-to-add first */
	if (dir == PATCH_STAGE && needs_prepare() ?
		    stage_here(dp) :
		    apply_selection(ui.r, dp->fd, dir)) {
		msg_repo_err();
		reload();
		return;
	}
	set_msg(false, "%s %zu line%s",
		dir == PATCH_STAGE ? "staged" : "unstaged", n,
		n == 1 ? "" : "s");
	dp->ranging = false;
	/*
	 * With all files shown, a file with no changes left here gives way
	 * to the next one, at its first change.
	 */
	if (ui.all_files) {
		ui.stay_in_section = true;
		was = xstrdup(ui.path);
	}
	if (moved)
		reload();
	else
		reload_path(ui.path);
	/* the reload found the cursor's line again (dview.c) */
	cursor_to_change(dp,
			 was && ui.path && strcmp(was, ui.path) ? 0 : dp->cur);
	dp->land = true;
	free(was);
}

/*
 * m marks or unmarks the changed line under the cursor and moves on.
 * Space, e and f then act on exactly the marked lines, which need not be
 * next to each other, such as the old and new version of one line in a
 * block where git lists several removals before the additions.
 */
void act_mark(void)
{
	struct dpane *dp = active_dp();
	struct row *rw;

	if (ui.active == P_SERIES) {
		act_series_mark();
		return;
	}
	if (!dp || !dp->fd || !dp->nrows)
		return;
	rw = &dp->rows[dp->cur];
	if (rw->kind != R_LINE || dp->fd->hunks[rw->h].lines[rw->j].op == ' ') {
		set_msg(false, "{mark} marks changed lines");
		return;
	}
	rw->marked = !rw->marked;
	if (rw->marked)
		dp->nmarked++;
	else
		dp->nmarked--;
	dp->ranging = false;
	if (dp->cur + 1 < dp->nrows)
		dp->cur++;
	set_msg(false, "%zu line%s marked", dp->nmarked,
		dp->nmarked == 1 ? "" : "s");
}

/*
 * gm marks a changed line and the one it is paired with (-a +A, as staging
 * pairs them), a changed line in one key. When both are marked it unmarks
 * them.
 */
void act_mark_pair(void)
{
	struct dpane *dp = active_dp();
	size_t i, other = 0;
	struct row *rw;
	bool on;
	long p;

	if (!dp || !dp->fd || !dp->nrows)
		return;
	rw = &dp->rows[dp->cur];
	if (rw->kind != R_LINE || dp->fd->hunks[rw->h].lines[rw->j].op == ' ') {
		set_msg(false, "{mark-pair} marks a changed line and its pair");
		return;
	}
	p = dline_partner(&dp->fd->hunks[rw->h], rw->j);
	if (p < 0) {
		set_msg(false,
			"this line has no pair on the other side: {mark} "
			"marks it alone");
		return;
	}
	for (i = 0; i < dp->nrows; i++)
		if (dp->rows[i].kind == R_LINE && dp->rows[i].h == rw->h &&
		    dp->rows[i].j == (size_t)p)
			other = i;
	on = !(rw->marked && dp->rows[other].marked);
	for (i = 0; i < 2; i++) {
		struct row *r = i ? &dp->rows[other] : rw;

		if (r->marked != on)
			dp->nmarked += on ? 1 : (size_t)-1;
		r->marked = on;
	}
	dp->ranging = false;
	/* on past the pair */
	i = other > dp->cur ? other : dp->cur;
	if (i + 1 < dp->nrows)
		dp->cur = i + 1;
	set_msg(false, "%zu line%s marked", dp->nmarked,
		dp->nmarked == 1 ? "" : "s");
}

void act_select_hunk(void)
{
	struct dpane *dp = active_dp();
	size_t i, first, last;

	if (!dp || !dp->nrows || dp->rows[dp->cur].kind == R_NOTE)
		return;
	i = dp->cur;
	while (i > 0 && dp->rows[i].kind != R_HUNK)
		i--;
	first = i;
	last = i;
	while (last + 1 < dp->nrows && dp->rows[last + 1].kind == R_LINE)
		last++;
	dp->ranging = true;
	dp->anchor = first + 1 <= last ? first + 1 : first;
	dp->cur = last;
}
