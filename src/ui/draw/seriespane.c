// SPDX-License-Identifier: MIT
/* The Series pane, the commits of the series and their branches. */
#include "ui/draw/seriespane.h"
#include "ui/ui_int.h"
#include "ui/view/sview.h"
#include "ui/base/text.h"
#include "ui/draw/frame.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

size_t series_len(void)
{
	return sv_rows();
}

int series_width(void)
{
	size_t k, w = 12, l;

	for (k = 0; k < series_len(); k++) {
		if (ui.sv.own && !k)
			continue;
		else
			l = 8 + strlen(ui.sv.lines[k - (ui.sv.own ? 1 : 0)]);
		if (l > w)
			w = l;
	}
	return (int)w;
}

/*
 * " (origin/main, dev)", local branches green and remote-tracking ones
 * red, as git log colours them. Returns the columns used.
 */
static int draw_branches(int y, int x, int w, const char *refs)
{
	bool first = true;
	int used = 0;
	attr_t row;
	short pair;

	if (w < 4)
		return 0;
	/* the row's attributes (the cursor's) come back after each name */
	attr_get(&row, &pair, NULL);
	used += put_text(y, x, w, " (", 2);
	while (*refs && used < w) {
		size_t n = strcspn(refs, " ");
		bool remote;
		remote = !strncmp(refs, "refs/remotes/", 13);

		size_t skip = remote				? 13 :
			      !strncmp(refs, "refs/heads/", 11) ? 11 :
								  0;

		if (!first)
			used += put_text(y, x + used, w - used, ", ", 2);
		first = false;
		attron(role_attr(remote ? C_DEL : C_ADD) | A_BOLD);
		used += put_text(y, x + used, w - used, refs + skip, n - skip);
		attr_set(row, pair, NULL);
		refs += n;
		while (*refs == ' ')
			refs++;
	}
	if (used < w)
		used += put_text(y, x + used, w - used, ")", 1);
	return used;
}

/*
 * The start of the row of the commit moved (move-commit) at line y: a
 * line to an arrow at its id, in place of the mark and the label. ind is
 * its mark of a merge or trailers, kept on the line. Returns the column
 * of the id, four to the right of the others where it fits.
 */
static int draw_arrow(int y, int x0, int w, char ind)
{
	bool fancy = ui.cfg.utf8 && !ui.cfg.ascii_lines && wcwidth(0x25b6) == 1;
	int shaft = w - 10, i;

	/* the id after the arrow, the shaft shorter where it would not fit */
	if (shaft > 9)
		shaft = 9;
	if (shaft < 1)
		shaft = 1;
	for (i = 0; i < shaft; i++) {
		if (i == 0 && ind != ' ')
			mvaddch(y, x0 + 1, (chtype)(unsigned char)ind);
		else
			put_text(y, x0 + 1 + i, 1, fancy ? "\xe2\x94\x80" : "-",
				 fancy ? 3 : 1);
	}
	put_text(y, x0 + 1 + shaft, 1, fancy ? "\xe2\x96\xb6" : ">",
		 fancy ? 3 : 1);
	return 1 + shaft + 2;
}

/*
 * The top row of the Series pane of height h, so that the cursor shows,
 * with the divider div between them. While a commit is placed the cursor
 * is the row it moves with.
 */
static void series_scroll(size_t div, int h)
{
	if (ui.scur < ui.stop)
		ui.stop = ui.scur;
	/* the divider takes a line when it is between the top and the cursor */
	while (ui.scur + (div > ui.stop && div <= ui.scur ? 1 : 0) >=
	       ui.stop + (size_t)h)
		ui.stop++;
}

/*
 * The mark of row k: > the cursor in the pane and * the row shown, also
 * without colours. While placing the arrow marks the commit moved.
 */
static char row_mark(size_t k)
{
	if (ui.place.on || k != ui.scur)
		return ' ';
	return ui.active == P_SERIES ? '>' : '*';
}

/*
 * Row k of the pane at line y, the commit idx of ids at row p of the
 * series (another one while a commit is placed). The commit moved has an
 * arrow, and its subject goes before its branches where both do not fit.
 * Returns how far l can scroll its subject.
 */
static int draw_commit(int y, int x0, int w, size_t k, size_t p, size_t idx)
{
	const char *line = ui.sv.lines[idx], *refs = ui.sv.refs[idx];
	int scroll = k == ui.scur && !ui.place.on ? ui.shscroll : 0;
	bool moving = ui.place.on && p == ui.place.at;
	const struct sview *s = &ui.sv;
	size_t idlen = strcspn(line, " ");
	char buf[64], l[32], ind;
	int x = 8;

	/* + a commit marked, as a marked line */
	ind = smark_has(s->ids[idx]) ? '+' :
	      s->merge[idx]	     ? 'M' :
	      sv_trailers(idx)	     ? '!' :
				       ' ';
	if (moving) {
		x = draw_arrow(y, x0, w, ind);
		if (refs && (int)(text_cols(line) + strlen(refs) + 4) > w - x)
			refs = NULL;
	} else {
		/* the subject from l's column on, marks where cut */
		sv_label(p, l, sizeof(l));
		snprintf(buf, sizeof(buf), "%c%c%-5s ", row_mark(k), ind, l);
		puts_at(y, x0, w, buf);
	}
	if (x >= w)
		return 0;
	/* the branches at it after the id, as git log shows them */
	if (refs && !scroll) {
		x += put_text(y, x0 + x, w - x, line, idlen);
		x += draw_branches(y, x0 + x, w - x, refs);
		line += idlen;
	}
	return puts_window(y, x0 + x, w - x, line, scroll);
}

static void draw_browse_series(int y0, int h, int w)
{
	const struct sview *s = &ui.sv;
	int x0 = ui.lay.list_x;
	size_t n = sv_rows(), off = s->own ? 1 : 0, k;
	/* the divider goes above the first row past the range */
	size_t div = s->bounded && s->inrange < s->n ? s->inrange + off :
						       (size_t)-1;
	int i;

	int smax = 0; /* how far l can scroll the cursor's subject */

	/* while placing, the cursor is the commit moved where it goes */
	ui.scur = ui.place.on ? ui.place.at + off : s->sel;
	/* l scrolls the subject under the cursor only */
	if (ui.shscroll_row != ui.scur) {
		ui.shscroll_row = ui.scur;
		ui.shscroll = 0;
	}
	series_scroll(div, h);
	for (i = 0, k = ui.stop; i < h && k < n; i++, k++) {
		if (k == div && i + 1 < h) {
			char d[256];

			snprintf(d, sizeof(d), "-- %s --",
				 s->base_name ? s->base_name : "upstream");
			attron(A_DIM);
			fill_line(y0 + i, x0, w);
			puts_at(y0 + i, x0 + 1, w - 1, d);
			attroff(A_DIM);
			i++;
		}
		if (k == ui.scur)
			attron((ui.place.on || ui.active == P_SERIES ?
					A_REVERSE :
					A_UNDERLINE) |
			       A_BOLD);
		fill_line(y0 + i, x0, w);
		if (s->own && !k) {
			char buf[32];

			snprintf(buf, sizeof(buf), "%c  work tree",
				 row_mark(k));
			puts_at(y0 + i, x0, w, buf);
		} else {
			int need = draw_commit(y0 + i, x0, w, k, k - off,
					       sv_place_index(k - off));

			if (k == ui.scur)
				smax = need;
		}
		attroff(A_REVERSE | A_UNDERLINE | A_BOLD);
	}
	ui.shscroll_max = smax;
	if (ui.shscroll > smax)
		ui.shscroll = smax;
	if (i < h && !s->end) {
		/*
		 * more below, loaded when the cursor gets there, past the
		 * range the upstream first
		 */
		char d[256];

		if (s->bounded && s->n == s->inrange)
			snprintf(d, sizeof(d), "-- %s --",
				 s->base_name ? s->base_name : "upstream");
		else
			snprintf(d, sizeof(d), "...");
		attron(A_DIM);
		fill_line(y0 + i, x0, w);
		puts_at(y0 + i, x0 + 1, w - 1, d);
		attroff(A_DIM);
	}
}

/*
 * The title while a commit is placed: where it is among the commits it
 * can move among, and HEAD when it would be the tip. The words go first
 * where it does not fit.
 */
static void place_title(void)
{
	size_t last = ui.sv.bounded ? ui.sv.inrange : ui.sv.n;
	char t[96];
	const char *tp = t;

	snprintf(t, sizeof(t), "Series %s Move commit\t  %s%zu/%zu",
		 ui.cfg.utf8 ? "\xe2\x80\x94" : "-",
		 ui.place.at ? "" : "HEAD  ", ui.place.at + 1, last);
	draw_pane_frame_fit(P_SERIES, &tp, 1);
}

void draw_series(void)
{
	int y0 = 2, h = ui.lay.series_h - 1, w = ui.lay.files_w;

	if (!ui.lay.series_h)
		return;
	if (ui.place.on)
		place_title();
	else
		draw_pane_frame(P_SERIES, "Series", shown_label());
	draw_browse_series(y0, h, w);
}
