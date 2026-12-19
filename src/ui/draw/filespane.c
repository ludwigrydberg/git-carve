// SPDX-License-Identifier: MIT
/* The Files pane, its sections and rows. */
#include "ui/draw/filespane.h"
#include "ui/ui_int.h"
#include "ui/view/state.h"
#include "ui/view/sview.h"
#include "ui/base/text.h"
#include "ui/draw/frame.h"
#include "ui/draw/diffpane.h"
#include "ui/view/items.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* No changes in the work tree. Say what to do instead, from row y on. */
static void files_hint(int y, int w)
{
	int x = ui.lay.list_x + 1;
	char hint[64];

	if (ui.split.active && ui.split.done) {
		puts_at(y, x, w - 1, "Split complete \xe2\x80\x94");
		puts_keys(y + 1, x, w - 1, "`{finish}` to finish");
	} else if (split_hint(hint, sizeof(hint))) {
		puts_at(y, x, w - 1, "Nothing to stage \xe2\x80\x94");
		puts_keys(y + 1, x, w - 1, hint);
	} else {
		puts_at(y, x, w - 1, "Nothing to stage");
	}
}

bool worktree_items(void)
{
	size_t k;

	for (k = 0; k < ui.nitems; k++)
		if (!ui.items[k].header && ui.items[k].sec != SEC_COMMIT)
			return true;
	/* untracked files folded, and files the filter hides */
	return ui.nuntracked > 0 || ui.filter;
}

/*
 * A section's colour, as git status has it, unstaged red, staged green,
 * the commit shown cyan. Without colours there is none, and bold does the
 * work.
 */
static attr_t sec_attr(enum sec sec)
{
	if (!ui.cfg.color)
		return 0;
	return role_attr(sec == SEC_STAGED ? C_ADD :
			 sec == SEC_COMMIT ? C_HUNK :
					     C_DEL);
}

/*
 * The Files title, with the filter's pattern and where the cursor is
 * among the files of its section, which } and { go through as the diff
 * title counts them.
 */
static void files_title(void)
{
	bool on = ui.fcur < ui.nitems && !ui.items[ui.fcur].header;
	size_t m, nth = 0, total = 0;
	char t[340], pos[48] = "";

	for (m = 0; on && m < ui.nitems; m++) {
		if (ui.items[m].header ||
		    ui.items[m].sec != ui.items[ui.fcur].sec)
			continue;
		total++;
		if (m <= ui.fcur)
			nth = total;
	}
	/* "3/14914" */
	if (total > 1)
		snprintf(pos, sizeof(pos), "%zu/%zu", nth, total);
	if (ui.filter)
		snprintf(t, sizeof(t), "/%.280s%s%s", ui.filter,
			 *pos ? "  " : "", pos);
	else
		snprintf(t, sizeof(t), "%s", pos);
	draw_pane_frame(P_FILES, "Files", *t ? t : NULL);
}

/* The first row shown, which keeps the cursor in view with its rows. */
static void files_scroll(int h)
{
	if (ui.fcur < ui.ftop || (ui.fcur == ui.ftop && ui.fcur != ui.fdrawn)) {
		/*
		 * moved onto the top row, show its section's and
		 * directory's rows too, but not when the view was scrolled
		 * there with Ctrl-E
		 */
		ui.ftop = ui.fcur;
		while (ui.ftop > 0 && ui.items[ui.ftop - 1].header &&
		       ui.fcur - (ui.ftop - 1) < (size_t)h)
			ui.ftop--;
	} else if (ui.freveal) {
		/* the list changed, show the top file with its section's row */
		while (ui.ftop > 0 && ui.items[ui.ftop - 1].header &&
		       ui.fcur - (ui.ftop - 1) < (size_t)h)
			ui.ftop--;
	}
	ui.freveal = false;
	ui.fdrawn = ui.fcur;
	if (ui.fcur >= ui.ftop + (size_t)h)
		ui.ftop = ui.fcur - (size_t)h + 1;
}

/* A directory's row, dimmed and its start cut off to fit. Returns its width. */
static int files_dir_row(int y, size_t k, int w, bool mine)
{
	char d[1024];
	int need;

	snprintf(d, sizeof(d), "%.*s", (int)ui.items[k].dirlen,
		 item_path(k + 1 < ui.nitems ? k + 1 : k));
	attron(A_DIM);
	fill_line(y, ui.lay.list_x, w);
	need = puts_scrolled(y, ui.lay.list_x + 1, w - 1, d,
			     mine ? ui.fhscroll : 0);
	attroff(A_DIM);
	return need;
}

/* A section's row, its name in bold and its colour, " Staged (2)". */
static void files_section_row(int y, size_t k, int w)
{
	const struct fitem *it = &ui.items[k];
	int x0 = ui.lay.list_x;
	size_t n = 0, m;
	char buf[1024];

	/* the section's files, up to the next section */
	for (m = k + 1;
	     m < ui.nitems && (!ui.items[m].header || item_is_dir(m)); m++)
		n += !ui.items[m].header;
	attron(A_BOLD | sec_attr(it->sec));
	if (it->sec == SEC_COMMIT) {
		/* the commit selected in the Series pane */
		char l[32];

		sv_label(ui.cpos, l, sizeof(l));
		snprintf(buf, sizeof(buf), "Commit %s (%zu)", l, n);
	} else if (it->untracked) {
		/* folded, the files are not in the list */
		snprintf(buf, sizeof(buf), "Untracked (%zu) %s", ui.nuntracked,
			 untracked_shown() ? "[-]" : "[+]");
	} else {
		snprintf(buf, sizeof(buf), "%s (%zu)",
			 it->sec == SEC_STAGED ? "Staged" : "Unstaged", n);
	}
	/* the cursor on it (the Untracked row, which folds): '>' */
	if (k == ui.fcur)
		attron(ui.active == P_FILES ? A_REVERSE : A_UNDERLINE);
	fill_line(y, x0, w);
	mvaddch(y, x0, k == ui.fcur ? '>' : ' ');
	puts_at(y, x0 + 1, w - 1, buf);
	attroff(A_BOLD | A_REVERSE | A_UNDERLINE | sec_attr(it->sec));
}

/*
 * A file's row, with a mark, the status letter and the name (old -> new
 * for a rename).
 */
static int files_file_row(int y, size_t k, int w, bool mine)
{
	const struct fitem *it = &ui.items[k];
	/* without a status entry, a file of the commit shown */
	const struct file_status *f = it->sec == SEC_COMMIT ? NULL :
							      &ui.fs[it->fi];
	char letter = !f		    ? ui.cfiles[it->fi].status :
		      f->unmerged	    ? 'U' :
		      it->sec == SEC_STAGED ? f->x :
					      f->y;
	const char *from = !f			 ? ui.cfiles[it->fi].from :
			   it->sec == SEC_STAGED ? f->from_x :
						   f->from_y;
	/* under its directory's row, indented, the name only */
	int in = it->dirlen ? 2 : 0, need, x0 = ui.lay.list_x;
	char buf[4], pb[1024];

	if (k == ui.fcur)
		attron(ui.active == P_FILES ? A_REVERSE : A_UNDERLINE);
	fill_line(y, x0, w);
	/* + in a v range of files */
	buf[0] = k == ui.fcur ? '>' : in_frange(k) ? '+' : ' ';
	buf[1] = letter;
	buf[2] = ' ';
	buf[3] = '\0';
	/* the letter in its section's colour, red for conflicts */
	attron(letter == 'U' ? role_attr(C_DEL) : sec_attr(it->sec));
	puts_at(y, x0, 3, buf);
	attroff(role_attr(C_DEL) | sec_attr(it->sec));
	snprintf(pb, sizeof(pb), "%s%s%s", from ? from : "", from ? " -> " : "",
		 item_path(k) + it->dirlen);
	need = puts_scrolled(y, x0 + 3 + in, w - 3 - in, pb,
			     mine ? ui.fhscroll : 0);
	attroff(A_REVERSE | A_UNDERLINE);
	return need;
}

void draw_files(void)
{
	int fmax = 0; /* how far h can scroll the cursor's rows */
	int y0 = ui.lay.files_y + 1, h = ui.lay.files_h, w = ui.lay.files_w;
	size_t k, dir = (size_t)-1;
	int i;

	files_title();
	if (!ui.nitems && ui.filter) {
		puts_at(y0 + 1, ui.lay.list_x + 1, w - 1,
			"No file matches the filter");
		puts_keys(y0 + 2, ui.lay.list_x + 1, w - 1,
			  "(`{clear}` clears it)");
		return;
	}
	if (!ui.nitems) {
		files_hint(y0 + 1, w);
		return;
	}
	files_scroll(h);
	/*
	 * h and l scroll only the selected file and its directory's row,
	 * and the other rows keep their end, the name, in view
	 */
	if (ui.fhscroll_row != ui.fcur) {
		ui.fhscroll_row = ui.fcur;
		ui.fhscroll = 0;
	}
	for (k = ui.fcur; k > 0 && k < ui.nitems; k--) {
		if (item_is_dir(k - 1)) {
			dir = k - 1;
			break;
		}
		if (ui.items[k - 1].header)
			break;
	}
	for (i = 0, k = ui.ftop; i < h && k < ui.nitems; i++, k++) {
		bool mine = k == ui.fcur || k == dir;
		int need;

		if (item_is_dir(k)) {
			need = files_dir_row(y0 + i, k, w, mine);
		} else if (ui.items[k].header) {
			files_section_row(y0 + i, k, w);
			continue;
		} else {
			need = files_file_row(y0 + i, k, w, mine);
		}
		if (mine)
			fmax = max_int(fmax, need);
	}
	ui.fhscroll_max = fmax;
	if (ui.fhscroll > fmax)
		ui.fhscroll = fmax;
	/* with only a commit listed, the hint goes below it */
	if (!worktree_items() && i + 3 <= h)
		files_hint(y0 + i + 1, w);
}
