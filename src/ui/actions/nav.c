// SPDX-License-Identifier: MIT
/* Moving the cursor and scrolling, in a pane and between panes and files. */
#include "ui/actions/nav.h"
#include "ui/view/sview.h"
#include "ui/ui_int.h"
#include "ui/base/msg.h"
#include "ui/view/dpload.h"
#include "ui/view/dview.h"
#include "ui/view/items.h"
#include "ui/view/focus.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static bool cross_file(int dir);

static void move_files(long delta)
{
	long step = delta > 0 ? 1 : -1;
	long c = (long)ui.fcur;
	long n = labs(delta);

	if (!ui.nitems)
		return;
	while (n--) {
		long nx = c + step;

		while (nx >= 0 && nx < (long)ui.nitems &&
		       !item_stop((size_t)nx))
			nx += step;
		if (nx < 0 || nx >= (long)ui.nitems)
			break;
		c = nx;
	}
	if ((size_t)c != ui.fcur) {
		ui.fcur = (size_t)c;
		dview_leave();
		select_item();
		/* diffs load once the cursor settles (next_key) */
		diffs_stale();
	}
}

void move_cursor(long delta)
{
	struct dpane *dp = active_dp();
	long c;

	if (ui.active == P_SERIES) {
		sv_select((long)ui.sv.sel + delta);
		return;
	}
	if (!dp) {
		move_files(delta);
		return;
	}
	if (!dp->nrows)
		return;
	c = (long)dp->cur + delta;
	/* one file at a time: only { and } leave it (all files: on into it) */
	if (labs(delta) < TO_END && (c < 0 || c >= (long)dp->nrows) &&
	    ui.all_files && cross_file(c < 0 ? -1 : 1))
		return;
	if (labs(delta) < TO_END && (c < 0 || c >= (long)dp->nrows) &&
	    dp->cur == (size_t)(c < 0 ? 0 : (long)dp->nrows - 1))
		set_msg(false, c < 0 ? "the start of the file: {prev-file} "
				       "opens the one before" :
				       "the end of the file: {next-file} opens "
				       "the next one");
	if (c < 0)
		c = 0;
	if (c >= (long)dp->nrows)
		c = (long)dp->nrows - 1;
	dp->cur = (size_t)c;
}

void next_pane(int dir)
{
	ui.active = pane_after(ui.active, dir);
}

void files_goto(size_t k)
{
	if (!item_stop(k) || k == ui.fcur)
		return;
	move_files((long)k > (long)ui.fcur ? 1 : -1);
	/* move_files steps over headers, go straight to k */
	if (ui.fcur != k) {
		ui.fcur = k;
		dview_leave();
		select_item();
		diffs_stale();
	}
}

/*
 * The nearest Files entry to k the cursor stops on, looking in direction
 * dir.
 */
static size_t files_entry(long k, int dir)
{
	if (k < 0)
		k = 0;
	if (k >= (long)ui.nitems)
		k = (long)ui.nitems - 1;
	while (k >= 0 && k < (long)ui.nitems && !item_stop((size_t)k))
		k += dir;
	if (k < 0 || k >= (long)ui.nitems)
		return ui.fcur;
	return (size_t)k;
}

void scroll_view(int dir)
{
	struct dpane *dp = active_dp();

	if (dp) {
		long h = dp->h > 0 ? dp->h : 1, b = dp->edges ? 1 : 0;
		long t = (long)dview_vtop(dp) + dir;
		long n = (long)dp->nrows + 2 * b, max = n > h ? n - h : 0;

		if (t < 0)
			t = 0;
		if (t > max)
			t = max;
		dview_set_vtop(dp, (size_t)t);
		h -= dview_above(dp);
		if (h < 1)
			h = 1;
		if (dp->cur < dp->top)
			dp->cur = dp->top;
		if (dp->cur >= dp->top + (size_t)h)
			dp->cur = dp->top + (size_t)h - 1;
		if (dp->cur >= dp->nrows && dp->nrows)
			dp->cur = dp->nrows - 1;
	} else {
		long h = ui.lay.files_h > 0 ? ui.lay.files_h : 1;
		long t = (long)ui.ftop + dir;
		long max = (long)ui.nitems > h ? (long)ui.nitems - h : 0;

		if (!ui.nitems)
			return;
		if (t < 0)
			t = 0;
		if (t > max)
			t = max;
		ui.ftop = (size_t)t;
		if (ui.fcur < ui.ftop)
			files_goto(files_entry((long)ui.ftop, 1));
		else if (ui.fcur >= ui.ftop + (size_t)h)
			files_goto(files_entry((long)ui.ftop + h - 1, -1));
	}
}

void place_cursor(int where)
{
	struct dpane *dp = active_dp();
	long h = dp ? dp->h : ui.lay.files_h,
	     cur = dp ? (long)dp->cur + (dp->edges ? 1 : 0) : (long)ui.fcur;
	long t = cur - (where == 0 ? 0 : where == 1 ? (h - 1) / 2 : h - 1);

	if (t < 0)
		t = 0;
	if (dp)
		dview_set_vtop(dp, (size_t)t);
	else
		ui.ftop = (size_t)t;
}

/*
 * H, M and L go to the top, middle or bottom row in view, below the rows
 * above the diff.
 */
void screen_cursor(int where)
{
	struct dpane *dp = active_dp();
	long top = dp ? (long)dp->top : (long)ui.ftop;
	long n = dp ? (long)dp->nrows : (long)ui.nitems;
	long h = dp ? dp->h - dview_above(dp) : ui.lay.files_h;
	long vis = n - top < h ? n - top : h;
	long k;

	if (vis <= 0)
		return;
	k = top + (where == 0 ? 0 : where == 1 ? (vis - 1) / 2 : vis - 1);
	/* a move within the view, which does not scroll for it */
	if (dp)
		dp->cur = dp->drawn_cur = (size_t)k;
	else
		files_goto(files_entry(k, where == 2 ? -1 : 1));
}

/* $ scrolls the diff text until the cursor line ends in view. */
void line_end(void)
{
	struct dpane *dp = active_dp();
	const struct dline *d;
	const struct row *rw;
	int w, text_w;
	size_t k;

	if (!dp || !dp->fd || dp->cur >= dp->nrows) {
		set_msg(false, LINE_SCROLL_MSG);
		return;
	}
	rw = &dp->rows[dp->cur];
	if (rw->kind != R_LINE) {
		dp->hscroll = 0;
		return;
	}
	d = &dp->fd->hunks[rw->h].lines[rw->j];
	w = (int)d->len;
	for (k = 0; k < d->len; k++)
		if (d->text[k] == '\t')
			w += ui.cfg.tabw - 1;
	text_w = dp->w - ROW_TEXT_X;
	dp->hscroll = w > text_w ? w - text_w : 0;
}

bool row_is_hunk(const struct dpane *dp, size_t i)
{
	return dp->rows[i].kind == R_HUNK ||
	       (dp->rows[i].kind == R_NOTE && dp->rows[i].j == CROW_HEAD);
}

static char row_op(const struct dpane *dp, size_t i)
{
	const struct row *rw = &dp->rows[i];

	if (rw->kind != R_LINE)
		return 0;
	return dp->fd->hunks[rw->h].lines[rw->j].op;
}

bool row_starts_change(const struct dpane *dp, size_t i)
{
	char op = row_op(dp, i);

	if (!op || op == ' ')
		return false;
	return !i || !row_op(dp, i - 1) || row_op(dp, i - 1) == ' ' ||
	       dp->rows[i - 1].h != dp->rows[i].h;
}

void move_to(int dir, bool (*want)(const struct dpane *, size_t),
	     const char *what)
{
	struct dpane *dp = active_dp();
	long i;

	if (!dp) {
		move_files(dir);
		return;
	}
	for (i = (long)dp->cur + dir; i >= 0 && i < (long)dp->nrows; i += dir) {
		if (want(dp, (size_t)i)) {
			dp->cur = (size_t)i;
			return;
		}
	}
	set_msg(false, "no %s %s", dir > 0 ? "next" : "previous", what);
}

/*
 * The entry after from in direction dir in section sec, other than the
 * file shown, or -1.
 */
static long next_in(enum sec sec, long from, int dir)
{
	long i;

	for (i = from + dir; i >= 0 && i < (long)ui.nitems; i += dir)
		if (!ui.items[i].header && ui.items[i].sec == sec &&
		    !(ui.path && !strcmp(item_path((size_t)i), ui.path)))
			return i;
	return -1;
}

/*
 * The next file of the section shown in direction dir, and with wrap
 * past its end the first (and before its start the last).
 */
static void step_file(int dir, bool wrap)
{
	enum sec sec = ui.active == P_STAGED ? SEC_STAGED :
		       ui.path_commit	     ? SEC_COMMIT :
					       SEC_UNSTAGED;
	long i, from = (long)ui.fcur;

	if (ui.active == P_FILES) {
		move_files(dir);
		return;
	}
	/*
	 * selected in another section (Unstaged, in the Staged pane): from
	 * the file's entry in this one, else from that section's edge
	 */
	if (ui.fcur < ui.nitems && ui.items[ui.fcur].sec != sec) {
		long first = -1, last = -1;

		from = -2;
		for (i = 0; i < (long)ui.nitems; i++) {
			if (ui.items[i].header || ui.items[i].sec != sec)
				continue;
			if (first < 0)
				first = i;
			last = i;
			if (ui.path && !strcmp(item_path((size_t)i), ui.path))
				from = i;
		}
		if (from == -2)
			from = first < 0 ? -1 : dir > 0 ? first - 1 : last + 1;
	}
	i = next_in(sec, from, dir);
	if (i < 0 && wrap) {
		i = next_in(sec, dir > 0 ? -1 : (long)ui.nitems, dir);
		if (i >= 0)
			set_msg(false, "from the %s file",
				dir > 0 ? "first" : "last");
	}
	if (i < 0) {
		set_msg(false, "no %s file with %s changes",
			dir > 0 ? "next" : "previous", sec_name(sec));
		return;
	}
	ui.fcur = (size_t)i;
	dview_leave();
	select_item();
	/* where it was left, the first time at its first change (dview.c) */
	diffs_stale();
	diffs_load();
}

void move_file(int dir)
{
	step_file(dir, true);
}

/*
 * After crossing into the next file, its first row is drawn below the bar
 * that follows the end of the file before, where the cursor was. Into the
 * file before, its last row is drawn above the bar it had.
 */
static void place_crossed(struct dpane *dp, int dir, int row)
{
	if (!dp->nrows)
		return;
	if (dir > 0) {
		dp->cur = dp->top = 0;
		dp->lead = row + 2;
		return;
	}
	dp->cur = dp->nrows - 1;
	dp->lead = 0;
	if (row < 2)
		dp->top = dp->cur;
	else if (dp->cur > (size_t)(row - 2))
		dp->top = dp->cur - (size_t)(row - 2);
	else
		dp->top = 0;
}

/*
 * With all files shown, moving past the end of a file goes on into the
 * next one, and past its start into the end of the one before. Returns
 * false when the cursor stays in the file. One file at a time it never
 * crosses (move_cursor).
 */
static bool cross_file(int dir)
{
	struct dpane *dp = active_dp();
	char *was;
	int row;

	if (!dp || dp->cur != (dir > 0 ? dp->nrows - 1 : 0))
		return false;
	if (dp->ranging) {
		set_msg(false, "a range stays within one file");
		return true;
	}
	/* the screen row of the cursor, which the view keeps */
	row = (int)(dp->cur - dp->top) + dp->lead;
	was = xstrdup(ui.path ? ui.path : "");
	step_file(dir, false);
	dp = active_dp();
	if (dp && ui.path && strcmp(was, ui.path) && ui.all_files)
		place_crossed(dp, dir, row);
	else if (dp && ui.path && strcmp(was, ui.path) && dp->nrows)
		dp->cur = dir > 0 ? 0 : dp->nrows - 1;
	free(was);
	return true;
}

/*
 * h and l in the Files or Series pane move their text sideways, half the
 * pane at a time. Files show the end of a path, and h goes towards its
 * start. Series show the start of a subject, and l goes towards its end.
 * Only the cursor's rows move, each as far as its text goes (draw_files,
 * draw_browse_series).
 */
static void list_hscroll(int dir)
{
	int step = ui.lay.files_w > 16 ? ui.lay.files_w / 2 : 8;
	bool series = ui.active == P_SERIES;
	int *off;
	int max;

	off = series ? &ui.shscroll : &ui.fhscroll;
	max = series ? ui.shscroll_max : ui.fhscroll_max;

	*off += (series ? dir : -dir) * step;
	if (*off > max)
		*off = max;
	if (*off < 0)
		*off = 0;
}

void hscroll(int dir)
{
	struct dpane *dp = active_dp();
	int step, text_w, widest = 0;
	size_t h, j, k;

	if (!dp) {
		list_hscroll(dir);
		return;
	}
	text_w = dp->w - ROW_TEXT_X;
	step = text_w > 16 ? text_w / 2 : 8;
	for (h = 0; dp->fd && h < dp->fd->nhunks; h++) {
		for (j = 0; j < dp->fd->hunks[h].nlines; j++) {
			const struct dline *d = &dp->fd->hunks[h].lines[j];
			int w = (int)d->len;

			/*
			 * bytes, with tabs at full width, are never less
			 * than shown
			 */
			for (k = 0; k < d->len; k++)
				if (d->text[k] == '\t')
					w += ui.cfg.tabw - 1;
			if (w > widest)
				widest = w;
		}
	}
	dp->hscroll += dir * step;
	if (dp->hscroll > widest - text_w)
		dp->hscroll = widest - text_w;
	if (dp->hscroll < 0)
		dp->hscroll = 0;
}

int page(void)
{
	struct dpane *dp = active_dp();
	int h;

	h = dp ? dp->h : ui.lay.files_h;

	return h > 2 ? h - 1 : 1;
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
