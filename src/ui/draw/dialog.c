// SPDX-License-Identifier: MIT
/* The dialog of a question, framed in the middle of the screen. */
#include "ui/draw/dialog.h"
#include "ui/base/paint.h"
#include "ui/base/text.h"
#include "ui/draw/frame.h"
#include "ui/draw/msgbox.h"

#include <stdio.h>
#include <string.h>

/* The widest the dialog grows, and the width it has at least. */
#define DIALOG_MAX_W 100
#define DIALOG_MIN_W 50

/* The columns of the widest line of the question, its rows and keys. */
static int dialog_want(const struct dialog *d)
{
	size_t want = text_cols(d->foot), i, c;
	const char *s = d->head;

	if (text_cols(d->title) + 6 > want)
		want = text_cols(d->title) + 6;
	while (*s) {
		size_t len = strcspn(s, "\n");

		c = (size_t)text_col(s, len, len);
		want = c > want ? c : want;
		s += len + (s[len] ? 1 : 0);
	}
	for (i = 0; i < d->nrows; i++) {
		c = text_cols(d->rows[i]);
		want = c > want ? c : want;
	}
	return (int)want;
}

/* The width of the dialog on this screen. */
static int dialog_width(const struct dialog *d)
{
	int w = dialog_want(d) + 4;

	if (w < DIALOG_MIN_W)
		w = DIALOG_MIN_W;
	if (w > DIALOG_MAX_W)
		w = DIALOG_MAX_W;
	return w > COLS - 2 ? COLS - 2 : w;
}

/*
 * Line j of the part that scrolls at (y, x), cols wide: the rows alone
 * where the question is pinned above them, else the lines of the
 * question, a blank line and the rows.
 */
static void dialog_line(const struct dialog *d, const struct wrapped *wr,
			bool pinned, size_t j, int y, int x, int cols)
{
	size_t hn = pinned ? 0 : wr->n + 1;

	if (!pinned && j < wr->n)
		puts_at(y, x, cols, wr->v[j]);
	else if (j < hn || j - hn >= d->nrows)
		return;
	else if (d->paint)
		draw_painted(y, x, cols, d->rows, d->nrows, j - hn, d->paint);
	else
		puts_at(y, x, cols, d->rows[j - hn]);
}

/* The frame of the dialog at (y0, x0) with its title and where it is. */
static void dialog_frame(const struct dialog *d, int y0, int x0, int h, int w,
			 size_t body)
{
	char t[96];

	attron(A_BOLD);
	draw_frame(y0, x0, h, w);
	snprintf(t, sizeof(t), " %s ", d->title);
	puts_at(y0, x0 + 2, w - 4, t);
	if (d->last) {
		snprintf(t, sizeof(t), " %zu-%zu of %zu ", d->top + 1,
			 d->top + d->page, body);
		if ((int)text_cols(t) + 4 < w)
			puts_at(y0 + h - 1, x0 + w - 2 - (int)text_cols(t),
				(int)text_cols(t), t);
	}
	attroff(A_BOLD);
}

bool draw_dialog(struct dialog *d)
{
	int w = dialog_width(d), cols = w - 4, avail, h, y0, x0, i;
	size_t body, pinned = 0, j;
	const char *foot = d->foot;
	struct wrapped wr = { 0 };

	if ((int)text_cols(foot) > cols)
		foot = d->foot_short;
	/* frame, a blank line and the keys, frame */
	avail = LINES - 2 - 4;
	if (too_small() || cols < 16 || (int)text_cols(foot) > cols ||
	    avail < 1)
		return false;
	wrap_text(&wr, d->head, cols);
	/* the question stays where its rows scroll under it */
	if (d->nrows && wr.n + 2 <= (size_t)avail)
		pinned = wr.n + 1;
	body = wr.n + (d->nrows ? 1 + d->nrows : 0) - pinned;
	d->page = body < (size_t)avail - pinned ? body : (size_t)avail - pinned;
	d->last = body - d->page;
	if (d->top > d->last)
		d->top = d->last;
	h = (int)(pinned + d->page) + 4;
	y0 = (LINES - h) / 2;
	x0 = (COLS - w) / 2;
	for (i = 0; i < h; i++)
		fill_line(y0 + i, x0, w);
	for (j = 0; j < wr.n && j < pinned; j++)
		puts_at(y0 + 1 + (int)j, x0 + 2, cols, wr.v[j]);
	for (j = 0; j < d->page; j++)
		dialog_line(d, &wr, pinned != 0, d->top + j,
			    y0 + 1 + (int)(pinned + j), x0 + 2, cols);
	attron(A_BOLD);
	puts_at(y0 + h - 2, x0 + 2, cols, foot);
	attroff(A_BOLD);
	dialog_frame(d, y0, x0, h, w, body);
	wrapped_free(&wr);
	return true;
}
