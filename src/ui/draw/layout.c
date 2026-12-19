// SPDX-License-Identifier: MIT
/* Where the panes go, side by side or stacked, for the terminal's size. */
#include "ui/draw/layout.h"
#include "ui/ui_int.h"
#include "ui/view/state.h"
#include "ui/draw/seriespane.h"
#include "ui/actions/nav.h"
#include "ui/view/sview.h"
#include "ui/view/focus.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* Rows the Series pane wants (title included), 0 when it is not shown. */
static int series_want(void)
{
	int want;

	if (!series_mode() || ui.series_hidden)
		return 0;
	/* the top and bottom lines of the frame */
	want = (int)series_len() + 2;
	/* the upstream divider, "..." for more */
	want += ui.sv.bounded && ui.sv.inrange < ui.sv.n;
	want += !ui.sv.end;
	return want;
}

/* v within lo..hi (hi wins when they cross). */
static int clamp(int v, int lo, int hi)
{
	if (v < lo)
		v = lo;
	if (v > hi)
		v = hi;
	return v;
}

static void layout_stacked(int body)
{
	int rows = body + 1, list, want = series_want(), d, h0;

	ui.lay.files_w = COLS;
	/*
	 * the lists get what they hold, up to half, and the diffs at least
	 * six
	 */
	list = want + 2 + (int)(ui.nitems ? ui.nitems : 2);
	if (list > rows / 2)
		list = rows / 2;
	if (list < 3)
		list = 3;
	if (rows - list < 6 && rows >= 9)
		list = rows - 6;
	/* the Message pane read gets rows of the lists too */
	if (ui.active == P_MESSAGE && ui.lay.msg_on && list > rows / 3)
		list = rows / 3 > 3 ? rows / 3 : 3;
	if (ui.lay.want_list_h)
		list = clamp(ui.lay.want_list_h, 3, rows - 6);
	/*
	 * the Series pane gets up to a third of them, the rest is for the
	 * files
	 */
	ui.lay.series_h = want < list / 3 ? want : list / 3;
	if (want && ui.lay.series_h < 3 && list >= 7)
		ui.lay.series_h = 3;
	if (want && ui.lay.want_series_h)
		ui.lay.series_h = clamp(ui.lay.want_series_h, 3, list - 3);
	ui.lay.files_y = 1 + ui.lay.series_h;
	ui.lay.files_h = list - 1 - ui.lay.series_h;
	d = rows - list;
	h0 = (d - 2) / 2;
	if (ui.lay.want_top_h)
		h0 = clamp(ui.lay.want_top_h, 1, d - 3);
	ui.dp[0].y = list + 2;
	ui.dp[0].h = h0;
	ui.dp[1].y = list + 3 + h0;
	ui.dp[1].h = d - 2 - h0;
	ui.dp[0].x = ui.dp[1].x = 0;
	ui.dp[0].w = ui.dp[1].w = COLS;
}

/*
 * The rows of the Message pane with its frame in a diff area of rows, 0
 * where it is hidden. A preview, by what it shows and never by the
 * length of the message, so that the diff stays put from commit to
 * commit: three rows for the draft, six for a commit, eight on a tall
 * terminal. Where that leaves the diff fewer than ten rows, its title
 * line alone. With the focus about two fifths of the terminal, or what
 * Ctrl-W made it, and the diff keeps five rows.
 */
static int message_rows(int rows)
{
	int want;

	if (!ui.lay.msg_on)
		return 0;
	if (ui.active == P_MESSAGE) {
		want = ui.lay.want_msg_h ? ui.lay.want_msg_h : LINES * 2 / 5;
		if (want > rows - 5)
			want = rows - 5;
		if (want < 3)
			want = rows >= 4 ? 3 : 0;
		return want;
	}
	want = !ui.ccommit ? 3 : LINES >= 48 ? 8 : 6;
	if (rows - want < 10)
		want = 1;
	return rows - want >= 3 ? want : 0;
}

/*
 * The diff area as the layouts above left it, from dp[0]'s title row to
 * dp[1]'s last row. The message pane goes on top of it when shown, then
 * one diff (in layout one the one of the cursor's section) or both.
 */
static void diff_area(void)
{
	int top = ui.dp[0].y - 1, bottom = ui.dp[1].y + ui.dp[1].h;
	int rows = bottom - top, k;

	ui.lay.msg_box = message_rows(rows);
	ui.lay.msg_x = ui.dp[0].x;
	ui.lay.msg_w = ui.dp[0].w;
	ui.lay.msg_y = top + 1;
	top += ui.lay.msg_box;
	rows = bottom - top;
	if (!ui.lay.one) {
		int h0 = ui.dp[0].h * (rows - 2) / (ui.dp[0].h + ui.dp[1].h);

		if (h0 < 2)
			h0 = 2;
		ui.dp[0].y = top + 1;
		ui.dp[0].h = h0;
		ui.dp[1].y = top + 2 + h0;
		ui.dp[1].h = rows - 2 - h0;
		return;
	}
	k = one_side();
	ui.dp[k].y = top + 1;
	ui.dp[k].h = rows - 1;
	ui.dp[!k].h = 0;
}

/*
 * The width of the Series and Files column, by the window and what it
 * shows and never by the pane with the cursor, so that it does not jump
 * as the cursor goes from pane to pane. A quarter of the window (20 to 40
 * columns), wider for the widest subject seen, as far as two fifths of
 * the window and so that the diff keeps 90 columns. A series loaded again
 * only widens it. The Message pane and the status line have the whole
 * subject.
 */
static int lists_width(void)
{
	int w = clamp(COLS / 4, 20, 40), most = COLS * 2 / 5, subj;

	if (series_mode() && !ui.series_hidden &&
	    series_width() + 1 > ui.lay.subj_w)
		ui.lay.subj_w = series_width() + 1;
	if (most > COLS - 90)
		most = COLS - 90;
	subj = ui.lay.subj_w < most ? ui.lay.subj_w : most;
	if (subj > w)
		w = subj;
	return w > COLS - 20 ? COLS / 2 : w;
}

static void layout_panes(void)
{
	int body = LINES - 4; /* title row, pane titles, status, msg */
	int rw, top_h, want;

	ui.lay.stacked = COLS < ui.lay.narrow_width;
	if (ui.lay.stacked) {
		layout_stacked(body);
		goto zoom;
	}
	ui.lay.files_w = ui.lay.want_left_w ?
				 clamp(ui.lay.want_left_w, 12, COLS - 20) :
				 lists_width();
	/* the title and rows of the Series pane above the Files pane */
	want = series_want();
	ui.lay.series_h = want < body / 3 ? want : body / 3;
	if (want && ui.lay.series_h < 3)
		ui.lay.series_h = body >= 9 ? 3 : 0;
	if (want && ui.lay.series_h && ui.lay.want_series_h)
		ui.lay.series_h = clamp(ui.lay.want_series_h, 3, body - 3);
	ui.lay.files_y = 1 + ui.lay.series_h;
	ui.lay.files_h = body - ui.lay.series_h;
	rw = COLS - ui.lay.files_w - 1;
	top_h = (body - 1) / 2;
	if (ui.lay.want_top_h)
		top_h = clamp(ui.lay.want_top_h, 1, body - 3);
	ui.dp[0].y = 2;
	ui.dp[0].x = ui.lay.files_w + 1;
	ui.dp[0].h = top_h;
	ui.dp[0].w = rw;
	ui.dp[1].y = 2 + top_h + 1;
	ui.dp[1].x = ui.lay.files_w + 1;
	ui.dp[1].h = body - top_h - 1;
	ui.dp[1].w = rw;
zoom:
	diff_area();
	/* zoomed, the active pane alone on the whole screen */
	if (ui.lay.zoom && ((ui.active == P_SERIES && !series_want()) ||
			    (ui.active == P_MESSAGE && !ui.lay.msg_box)))
		ui.lay.zoom = false;
	if (!ui.lay.zoom)
		return;
	ui.lay.msg_box = 0;
	ui.dp[0].h = ui.dp[1].h = 0;
	if (ui.active == P_MESSAGE) {
		ui.lay.series_h = ui.lay.files_h = 0;
		ui.lay.msg_y = 2;
		ui.lay.msg_x = 0;
		ui.lay.msg_w = COLS;
		ui.lay.msg_box = body + 1;
		return;
	}
	if (ui.active == P_UNSTAGED || ui.active == P_STAGED) {
		struct dpane *z = &ui.dp[ui.active == P_STAGED];

		ui.lay.series_h = ui.lay.files_h = 0;
		z->y = 2;
		z->x = 0;
		z->w = COLS;
		z->h = body;
		return;
	}
	ui.lay.files_w = COLS;
	if (ui.active == P_SERIES) {
		ui.lay.series_h = body + 1;
		ui.lay.files_h = 0;
	} else {
		ui.lay.series_h = 0;
		ui.lay.files_y = 1;
		ui.lay.files_h = body;
	}
}

/*
 * Each pane's title line becomes the top of its frame and its last row
 * the bottom. Side by side the left frames take the column between the
 * lists and the diffs.
 */
static void frame_panes(void)
{
	struct ui_layout *l = &ui.lay;
	int lw = l->files_w + (!l->zoom && !l->stacked), k;

	memset(l->box, 0, sizeof(l->box));
	if (l->series_h < 3)
		l->series_h = 0;
	if (l->series_h) {
		l->box[P_SERIES] = (struct box){ 1, 0, l->series_h, lw };
		l->series_h--;
	}
	if (l->files_h > 0) {
		l->box[P_FILES] =
			(struct box){ l->files_y, 0, l->files_h + 1, lw };
		l->files_h--;
	}
	l->list_x = 1;
	l->files_w = lw - 2;
	l->msg_h = l->msg_box >= 3 ? l->msg_box - 2 : 0;
	if (l->msg_box)
		l->box[P_MESSAGE] = (struct box){ l->msg_y - 1, l->msg_x,
						  l->msg_box, l->msg_w };
	for (k = 0; k < 2; k++) {
		struct dpane *dp = &ui.dp[k];

		if (dp->h > 0) {
			l->box[P_UNSTAGED + k] = (struct box){ dp->y - 1, dp->x,
							       dp->h + 1,
							       dp->w };
			dp->h--;
		}
		dp->x++;
		dp->w -= 2;
		/* the bar of the file shown, in the view of all files */
		if (ui.all_files && dp->h > 1) {
			dp->y++;
			dp->h--;
		}
	}
}

void layout(void)
{
	layout_panes();
	frame_panes();
}
