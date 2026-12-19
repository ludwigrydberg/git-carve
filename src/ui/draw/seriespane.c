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
 * The marker of where a commit goes (move-commit), at line y: a line,
 * then what Enter does there.
 */
static void draw_place(int y, int x0, int w)
{
	size_t gap = ui.place.gap, row = ui.place.row;
	const char *id = ui.sv.ids[row];
	bool here = gap == row || gap == row + 1;
	char t[96];

	if (here)
		snprintf(t, sizeof(t), "%.7s is here", id);
	else
		snprintf(t, sizeof(t), "Move %.7s here", id);
	attron(A_REVERSE | A_BOLD);
	fill_line(y, x0, w);
	puts_at(y, x0, w, ">");
	if (w > 16)
		mvhline(y, x0 + 8, line_ch(ACS_HLINE, '-'), 7);
	if (w > 17)
		puts_at(y, x0 + 17, w - 17, t);
	attroff(A_REVERSE | A_BOLD);
}

/*
 * The top row of the Series pane of height h, so that the cursor shows,
 * or while placing the marker, with the divider div between them.
 */
static void series_scroll(size_t off, size_t div, int h)
{
	/* the marker of a placing is the cursor, a line of its own */
	if (ui.place.on) {
		size_t at = ui.place.gap + off;

		if (at < ui.stop)
			ui.stop = at;
		while (at + 1 + (div > ui.stop && div < at ? 1 : 0) >
		       ui.stop + (size_t)h - 1)
			ui.stop++;
	}
	if (ui.scur < ui.stop)
		ui.stop = ui.scur;
	/* the divider takes a line when it is between the top and the cursor */
	while (!ui.place.on &&
	       ui.scur + (div > ui.stop && div <= ui.scur ? 1 : 0) >=
		       ui.stop + (size_t)h)
		ui.stop++;
}

/*
 * The mark of row k: > the cursor in the pane and * the row shown, also
 * without colours, and while placing * the commit placed.
 */
static char row_mark(size_t k, size_t off)
{
	if (ui.place.on)
		return k == ui.place.row + off ? '*' : ' ';
	if (k != ui.scur)
		return ' ';
	return ui.active == P_SERIES ? '>' : '*';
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

	ui.scur = s->sel;
	/* l scrolls the subject under the cursor only */
	if (ui.shscroll_row != ui.scur) {
		ui.shscroll_row = ui.scur;
		ui.shscroll = 0;
	}
	series_scroll(off, div, h);
	for (i = 0, k = ui.stop; i < h && k < n; i++, k++) {
		char buf[512], l[32];

		if (ui.place.on && k == ui.place.gap + off) {
			draw_place(y0 + i, x0, w);
			if (++i >= h)
				break;
		}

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
		char mark = row_mark(k, off);

		if (k == ui.scur && !ui.place.on)
			attron((ui.active == P_SERIES ? A_REVERSE :
							A_UNDERLINE) |
			       A_BOLD);
		fill_line(y0 + i, x0, w);
		if (s->own && !k) {
			snprintf(buf, sizeof(buf), "%c  work tree", mark);
			puts_at(y0 + i, x0, w, buf);
		} else {
			int need;

			int x = 8;
			const char *line = s->lines[k - off];
			size_t idlen = strcspn(line, " ");

			/* the subject from l's column on, marks where cut */
			sv_label(k - off, l, sizeof(l));
			/* + a commit marked, as a marked line */
			snprintf(buf, sizeof(buf), "%c%c%-5s ", mark,
				 smark_has(s->ids[k - off]) ? '+' :
				 s->merge[k - off]	    ? 'M' :
				 sv_trailers(k - off)	    ? '!' :
							      ' ',
				 l);
			puts_at(y0 + i, x0, w, buf);
			/* the branches at it after the id, as git log shows them */
			if (s->refs[k - off] &&
			    !(k == ui.scur && ui.shscroll)) {
				x += put_text(y0 + i, x0 + x, w - x, line,
					      idlen);
				x += draw_branches(y0 + i, x0 + x, w - x,
						   s->refs[k - off]);
				line += idlen;
			}
			need = puts_window(y0 + i, x0 + x, w - x, line,
					   k == ui.scur ? ui.shscroll : 0);
			if (k == ui.scur)
				smax = need;
		}
		attroff(A_REVERSE | A_UNDERLINE | A_BOLD);
	}
	/* below the last row: the start of the series */
	if (ui.place.on && k == n && ui.place.gap + off == n && i < h)
		draw_place(y0 + i++, x0, w);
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

void draw_series(void)
{
	int y0 = 2, h = ui.lay.series_h - 1, w = ui.lay.files_w;

	if (!ui.lay.series_h)
		return;
	draw_pane_frame(P_SERIES, "Series", shown_label());
	draw_browse_series(y0, h, w);
}
