// SPDX-License-Identifier: MIT
/* The diff panes, one file or all of them, with their gutter. */
#include "ui/draw/diffpane.h"
#include "ui/ui_int.h"
#include "ui/view/dcache.h"
#include "ui/view/state.h"
#include "read/linemap.h"
#include "ui/base/text.h"
#include "ui/base/keys.h"
#include "ui/actions/nav.h"
#include "ui/view/dpload.h"
#include "ui/view/items.h"
#include "ui/view/focus.h"
#include "ui/view/dprows.h"
#include "ui/view/dview.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

bool in_frange(size_t k)
{
	size_t a = ui.fanchor < ui.fcur ? ui.fanchor : ui.fcur;
	size_t b = ui.fanchor < ui.fcur ? ui.fcur : ui.fanchor;

	return ui.franging && ui.active == P_FILES && k >= a && k <= b &&
	       !ui.items[k].header && ui.items[k].sec == ui.items[ui.fcur].sec;
}

static bool in_range(const struct dpane *dp, size_t i)
{
	size_t a = dp->anchor, b = dp->cur;

	if (!dp->ranging)
		return false;
	if (a > b) {
		size_t t = a;

		a = b;
		b = t;
	}
	return i >= a && i <= b;
}

/* Keep the cursor and selection markers visible without colour. */
static void draw_diff_gutter(int y, int x, bool marked, bool ranged,
			     bool cursor, bool active)
{
	attr_t focus = cursor && active ? role_attr(C_TITLE_ACT) : 0;

	attron(focus);
	mvaddch(y, x, cursor ? '>' : ' ');
	mvaddch(y, x + 1, marked ? '+' : ranged ? '*' : ' ');
	attroff(focus);
}

/*
 * The rows of a diff pane from its first row shown, in rows screen rows
 * from y0. Returns how many were drawn.
 */
static int draw_rows(struct dpane *dp, int y0, int rows, bool active)
{
	size_t i;
	int y;

	for (y = 0, i = dp->top; y < rows && i < dp->nrows; y++, i++) {
		int yy = y0 + y, x = dp->x, w = dp->w;
		const struct row *rw = &dp->rows[i];
		attr_t cattr = 0;
		bool selected = in_range(dp, i) || rw->marked;
		char buf[64];

		if (selected)
			attron(role_attr(C_SEL));
		if (i == dp->cur && !active)
			attron(A_UNDERLINE);
		fill_line(yy, x, w);
		draw_diff_gutter(yy, x, rw->marked, in_range(dp, i),
				 i == dp->cur, active && !selected);
		x += ROW_MARGIN;
		w -= ROW_MARGIN;
		switch (rw->kind) {
		case R_NOTE: {
			/*
			 * in conflict rows ours look removed and theirs
			 * added
			 */
			static const int role[] = {
				[CROW_NOTE] = C_DIM,   [CROW_HEAD] = C_HUNK,
				[CROW_OURS] = C_DEL,   [CROW_BASE] = C_DIM,
				[CROW_THEIRS] = C_ADD,
			};
			attr_t a;

			a = selected ?
				    0 :
				    role_attr(
					    role[rw->j <= CROW_THEIRS ? rw->j :
									0]);

			attron(a);
			put_text_from(yy, x + 1, w - 1, rw->note,
				      strlen(rw->note),
				      rw->j == CROW_NOTE ? 0 : dp->hscroll);
			attroff(a);
			break;
		}
		case R_HUNK: {
			const struct hunk *h = &dp->fd->hunks[rw->h];
			char hb[512];

			snprintf(hb, sizeof(hb), "@@ -%d,%d +%d,%d @@%s%s",
				 h->old_start, h->old_count, h->new_start,
				 h->new_count, *h->section ? " " : "",
				 h->section);
			if (!selected)
				attron(role_attr(C_HUNK));
			puts_at(yy, x, w, hb);
			attroff(role_attr(C_HUNK));
			break;
		}
		case R_LINE: {
			char o[8] = "", n[8] = "";
			const struct dline *d =
				&dp->fd->hunks[rw->h].lines[rw->j];

			if (d->old_no)
				snprintf(o, sizeof(o), "%d", d->old_no);
			if (d->new_no)
				snprintf(n, sizeof(n), "%d", d->new_no);
			snprintf(buf, sizeof(buf), "%5s %5s ", o, n);
			puts_at(yy, x, w, buf);
			/* the line text is scrolled (h / l): more on the left */
			if (dp->hscroll && w > 12) {
				attron(A_BOLD);
				puts_at(yy, x + 11, 1, more_left());
				attroff(A_BOLD);
			}
			if (!selected) {
				if (d->op == '+')
					cattr = role_attr(C_ADD);
				else if (d->op == '-')
					cattr = role_attr(C_DEL);
			}
			attron(cattr);
			buf[0] = d->op;
			buf[1] = '\0';
			if (w > 12)
				puts_at(yy, x + 12, 1, buf);
			if (w > 13) {
				int used = put_dline(yy, x + 13, w - 13, d,
						     dp->hscroll);

				if (d->no_eol && used + 3 < w - 13)
					puts_at(yy, x + 13 + used + 1,
						w - 14 - used, "\\ no newline");
				if (d->op != ' ' && !selected)
					draw_intraline(yy, x + 13, w - 13,
						       &dp->fd->hunks[rw->h],
						       rw->j, dp->hscroll,
						       i == dp->cur);
				if (d->op == '+' && !selected)
					draw_ws_errors(yy, x + 13, w - 13, d,
						       dp->hscroll);
				mark_more_right(yy, x + 13, w - 13,
						text_col(d->text, d->len,
							 d->len) -
							dp->hscroll);
			}
			attroff(cattr);
			break;
		}
		}
		attroff(A_REVERSE | A_UNDERLINE | role_attr(C_SEL));
	}
	return y;
}

/* The Files entry of the file the diff panes show, in section sec, or -1. */
static long section_entry(enum sec sec)
{
	size_t k;

	for (k = 0; ui.path && k < ui.nitems; k++)
		if (!ui.items[k].header && ui.items[k].sec == sec &&
		    !strcmp(item_path(k), ui.path))
			return (long)k;
	return -1;
}

/*
 * A file's bar in the view of all files, its status letter and path, and
 * how many lines its diff adds and removes when it is loaded.
 */
static void draw_file_bar(int y, const struct dpane *dp, size_t k,
			  const struct fdiff *fd)
{
	const struct fitem *it = &ui.items[k];
	char buf[1100], counts[48], letter;
	int add = 0, del = 0, cw;
	size_t h, j;

	if (it->sec == SEC_COMMIT) {
		letter = ui.cfiles[it->fi].status;
	} else {
		const struct file_status *f = &ui.fs[it->fi];

		letter = f->unmerged	       ? 'U' :
			 it->sec == SEC_STAGED ? f->x :
						 f->y;
	}

	attron(role_attr(C_STATUS) | A_BOLD);
	fill_line(y, dp->x, dp->w);
	snprintf(buf, sizeof(buf), " %c %s", letter, item_path(k));
	puts_at(y, dp->x, dp->w, buf);
	for (h = 0; fd && h < fd->nhunks; h++)
		for (j = 0; j < fd->hunks[h].nlines; j++) {
			add += fd->hunks[h].lines[j].op == '+';
			del += fd->hunks[h].lines[j].op == '-';
		}
	cw = snprintf(counts, sizeof(counts), "+%d -%d ", add, del);
	if (fd && (int)strlen(buf) + cw + 2 < dp->w)
		puts_at(y, dp->x + dp->w - cw, cw, counts);
	attroff(role_attr(C_STATUS) | A_BOLD);
}

/* A file's diff from the diff cache, for the view of all files. */
static void preview_of(struct dpane *pv, const struct dpane *dp, size_t k)
{
	*pv = (struct dpane){ .x = dp->x,
			      .w = dp->w,
			      .hscroll = dp->hscroll,
			      .cur = (size_t)-1 };
	if (dp_preview(pv, item_path(k), ui.items[k].sec == SEC_STAGED))
		return;
	/* the cache is on its way after a command, or does not hold it */
	if (dcache_busy() || dcache_wanted())
		dp_push_note(pv, "(loading)");
	else
		dp_push_note(pv, "(shown when the cursor gets here)");
}

static void preview_free(struct dpane *pv)
{
	dp_clear(pv);
	free(pv->rows);
}

/* The entry of the file before or after entry k in its section, or -1. */
static long next_entry(long k, int dir)
{
	enum sec sec = ui.items[k].sec;

	for (k += dir; k >= 0 && k < (long)ui.nitems; k += dir) {
		if (ui.items[k].sec != sec)
			return -1;
		if (!ui.items[k].header)
			return k;
	}
	return -1;
}

/*
 * Below the file shown, the files after it in its section, each with its
 * bar. Their diffs come from the diff cache and run no git. A file not in
 * it loads when the cursor gets there.
 */
static void draw_following(const struct dpane *dp, long k, int used)
{
	int y = dp->y + used, end = dp->y + dp->h;

	while ((k = next_entry(k, 1)) >= 0 && y < end) {
		struct dpane pv;

		preview_of(&pv, dp, (size_t)k);
		draw_file_bar(y++, dp, (size_t)k, pv.fd);
		y += draw_rows(&pv, y, end - y, false);
		preview_free(&pv);
	}
}

/*
 * The view follows the cursor in rows rows of the pane. A cursor that
 * moves down keeps a third of the pane below it while more diff follows,
 * to show what comes next, and one that moves up a third above it. One
 * that landed after Space or undo keeps both. Keys that only scroll the
 * view leave the cursor where it is and are not undone here. With
 * nothing more below the view scrolls no further than the last row and
 * the after rows that follow it (the row of the next file) need.
 *
 * A view that only got smaller (the Message pane read, a smaller
 * terminal) keeps the cursor in it, and the rows it had come back with
 * the room: the top the view would have is kept until the cursor moves
 * or a key scrolls or the diff changes.
 */
static void follow_cursor(struct dpane *dp, int rows, bool more_below,
			  size_t after)
{
	size_t b = dp->edges ? 1 : 0, top = dview_vtop(dp);
	bool down = dp->land || dp->cur > dp->drawn_cur;
	bool up = dp->land || dp->cur < dp->drawn_cur;
	size_t cur = dp->cur + b, n = dp->nrows + b;
	size_t h = rows > 0 ? (size_t)rows : 1;
	size_t most, m;

	/* nothing moved it since it was drawn: where it was meant to be */
	if (dp->view_ok && !down && !up && top == dp->drawn_vtop &&
	    dp->nrows == dp->view_n)
		top = dp->view_vtop;
	dp->view_vtop = top;
	most = n + after > h ? n + after - h : 0;
	m = h >= 9 ? h / 3 : (h - 1) / 2;
	if (up && cur < top + m)
		top = cur > m ? cur - m : 0;
	if (down && cur + m >= top + h) {
		top = cur + m + 1 - h;
		if (!more_below && top > most)
			top = most;
	}
	if (down || up)
		dp->view_vtop = top;
	if (cur < top)
		top = cur;
	if (cur >= top + h)
		top = cur + 1 - h;
	dview_set_vtop(dp, top);
	dp->drawn_vtop = top;
	dp->view_n = dp->nrows;
	dp->view_ok = true;
	dp->drawn_cur = dp->cur;
	dp->land = false;
}

/*
 * The view of all files. The bar at the top names the file at the top of
 * the view. After crossing into a file, the end of the file before stays
 * above it (dp->lead rows with the file's bar) until the view scrolls.
 */
static void draw_all_files(struct dpane *dp, long k, bool active)
{
	long before = next_entry(k, -1);
	struct dpane pv = { 0 };
	int rows, used;

	if (before < 0)
		dp->lead = 0;
	if (dp->lead) {
		preview_of(&pv, dp, (size_t)before);
		if (dp->lead - 1 > (int)pv.nrows)
			dp->lead = (int)pv.nrows + 1;
	}
	/* the lead scrolls away first when the cursor goes down */
	if (dp->cur >= dp->top) {
		size_t upto = dp->cur - dp->top + 1;
		int room = upto < (size_t)dp->h ? dp->h - (int)upto : 0;

		if (dp->lead > room)
			dp->lead = room;
	}
	dp->edges = false;
	rows = dp->h - dp->lead;
	follow_cursor(dp, rows, next_entry(k, 1) >= 0, 0);
	if (dp->lead) {
		draw_file_bar(dp->y - 1, dp, (size_t)before, pv.fd);
		pv.top = pv.nrows - (size_t)(dp->lead - 1);
		draw_rows(&pv, dp->y, dp->lead - 1, false);
		draw_file_bar(dp->y + dp->lead - 1, dp, (size_t)k, dp->fd);
	} else {
		draw_file_bar(dp->y - 1, dp, (size_t)k, dp->fd);
	}
	preview_free(&pv);
	used = draw_rows(dp, dp->y + dp->lead, rows, active);
	draw_following(dp, k, dp->lead + used);
}

/* The entry at the far end of k's section in direction dir, or k. */
static long far_entry(long k, int dir)
{
	long n;

	while ((n = next_entry(k, dir)) >= 0)
		k = n;
	return k;
}

/*
 * In the view of one file, a row that names the file before or after it
 * in its section and the key that opens it, past the last file the first
 * (wrap). It is no row of the diff: the cursor stays in the file.
 */
static void draw_neighbour(int y, const struct dpane *dp, long k, int dir,
			   bool wrap)
{
	bool arrows = ui.cfg.utf8 && !ui.cfg.ascii_lines;
	attr_t a = ui.cfg.color ? A_DIM : A_REVERSE;
	struct strbuf key = STRBUF_INIT;
	char buf[1100];
	size_t at, of;
	int i;

	file_place(ui.items[k].sec, &at, &of);
	keys_subst(&ui.keys, dir > 0 ? "{next-file}" : "{prev-file}", &key,
		   false);
	snprintf(buf, sizeof(buf), " %s %s  %zu/%zu  %s%s ",
		 dir > 0 ? (arrows ? "\xe2\x96\xbc" : "v") :
			   (arrows ? "\xe2\x96\xb2" : "^"),
		 key.buf, wrap ? (dir > 0 ? 1 : of) : at + (size_t)dir, of,
		 item_path((size_t)k), wrap ? "  (wrap)" : "");
	sb_release(&key);
	attron(a);
	for (i = 0; i < dp->w; i++)
		mvaddch(y, dp->x + i, line_ch(ACS_HLINE, '-'));
	puts_at(y, dp->x + 2, dp->w - 4, buf);
	attroff(a);
}

void draw_diff(struct dpane *dp, bool active)
{
	enum sec sec = dp == &ui.dp[1] ? SEC_STAGED :
		       dp->commit      ? SEC_COMMIT :
					 SEC_UNSTAGED;
	long k = section_entry(sec), prev, next;
	int y = dp->y, h = dp->h, used;
	bool wrap_prev = false, wrap_next = false;

	if (dp->h <= 0)
		return;
	if (k >= 0 && ui.all_files) {
		draw_all_files(dp, k, active);
		return;
	}
	dp->lead = 0;
	prev = k >= 0 ? next_entry(k, -1) : -1;
	next = k >= 0 ? next_entry(k, 1) : -1;
	/* { and } go round: the first file's previous is the last one */
	if (k >= 0 && prev < 0 && far_entry(k, 1) != k) {
		prev = far_entry(k, 1);
		wrap_prev = true;
	}
	if (k >= 0 && next < 0 && far_entry(k, -1) != k) {
		next = far_entry(k, -1);
		wrap_next = true;
	}
	/* the row of the file before scrolls above the first row */
	dp->edges = prev >= 0 && h > 2;
	/* one file: only the row of the next file follows its end */
	follow_cursor(dp, h, false, next >= 0 ? 1 : 0);
	if (dview_above(dp)) {
		draw_neighbour(y++, dp, prev, -1, wrap_prev);
		h--;
	}
	used = draw_rows(dp, y, h, active);
	if (next >= 0 && used < h)
		draw_neighbour(y + used, dp, next, 1, wrap_next);
}

bool cursor_has_pair(void)
{
	const struct dpane *dp = active_dp();
	const struct row *row;

	if (!dp || !dp->fd || dp->cur >= dp->nrows)
		return false;
	row = &dp->rows[dp->cur];
	if (row->kind != R_LINE ||
	    dline_partner(&dp->fd->hunks[row->h], row->j) < 0)
		return false;
	return true;
}
