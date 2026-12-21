// SPDX-License-Identifier: MIT
/* Drawing the screen, from the panes and what surrounds them. */
#include "ui/draw/draw.h"
#include "ui/ui_int.h"
#include "base/spawn.h"
#include "ui/base/text.h"
#include "ui/base/keys.h"
#include "ui/draw/frame.h"
#include "ui/draw/layout.h"
#include "ui/draw/msgbox.h"
#include "ui/draw/filespane.h"
#include "ui/draw/diffpane.h"
#include "ui/draw/msgpane.h"
#include "ui/view/items.h"
#include "ui/draw/seriespane.h"
#include "ui/view/filestat.h"

/* draw_under(): the screen drawn but not sent, an overlay goes on top */
static bool draw_held;

/*
 * Narrow (COLS below carve.narrowWidth): the lists across the whole
 * width on top, the two diffs below them, each as wide as the screen.
 */

/* The room for a diff pane's title. */
#define TITLE_LEN 1024

/* How many lines the diff fd adds and removes. */
static void diff_counts(const struct fdiff *fd, int *add, int *del)
{
	size_t h, j;

	*add = *del = 0;
	for (h = 0; fd && h < fd->nhunks; h++)
		for (j = 0; j < fd->hunks[h].nlines; j++) {
			*add += fd->hunks[h].lines[j].op == '+';
			*del += fd->hunks[h].lines[j].op == '-';
		}
}

/*
 * The frame of diff pane k (0 unstaged or a commit, 1 staged) with its
 * title: label and path ("old -> new" for a rename), where the file is
 * among those of its section, the lines it adds and removes, the view
 * options when not the defaults, the marks, and the keys to the files
 * before and after it. A narrow pane drops the key names, then the keys,
 * then shortens the label and the path, then drops the counts, down to
 * "U  core.c  4/12". The options and the marks always stay.
 */
static void diff_frame(int k, const char *label, const char *shrt,
		       const char *letter)
{
	const struct file_status *f = cur_fs();
	const char *from = !f ? NULL : k ? f->from_x : f->from_y;
	enum sec sec = k	       ? SEC_STAGED :
		       ui.dp[0].commit ? SEC_COMMIT :
					 SEC_UNSTAGED;
	struct strbuf keys = STRBUF_INIT, few = STRBUF_INIT;
	char t[5][TITLE_LEN], place[48] = "", counts[48] = "";
	char extra[160] = "", p[TITLE_LEN / 2];
	const char *base, *v[5] = { t[0], t[1], t[2], t[3], t[4] };
	int add, del, n = 0;
	size_t at, of;

	snprintf(p, sizeof(p), "%s%s%s", from ? from : "", from ? " -> " : "",
		 ui.path);
	base = strrchr(ui.path, '/') ? strrchr(ui.path, '/') + 1 : ui.path;
	if (file_place(sec, &at, &of) && of > 1) {
		snprintf(place, sizeof(place), "  %zu/%zu", at, of);
		keys_subst(&ui.keys, "  {prev-file} prev  {next-file} next",
			   &keys, false);
		keys_subst(&ui.keys, "  {prev-file}{next-file}", &few, false);
	}
	if (ui.dp[k].fd) {
		diff_counts(ui.dp[k].fd, &add, &del);
		snprintf(counts, sizeof(counts), "  +%d -%d", add, del);
	}
	if (ui.dopts.context != 3)
		n = snprintf(extra, sizeof(extra), "  [-U%d]",
			     ui.dopts.context);
	snprintf(extra + n, sizeof(extra) - (size_t)n, "%s%s%s%s",
		 ui.dopts.function_context ? "  [-W]" : "",
		 ui.dopts.ignore_ws ? "  [-w (view only)]" : "",
		 ui.all_files ? "  [all files]" : "",
		 ui.lay.zoom ? "  [zoom]" : "");
	/* how many lines are marked, whatever is on screen */
	if (ui.dp[k].nmarked) {
		n = (int)strlen(extra);
		snprintf(extra + n, sizeof(extra) - (size_t)n, "  [%zu marked]",
			 ui.dp[k].nmarked);
	}
	snprintf(t[0], TITLE_LEN, "%s: %s%s%s%s%s", label, p, place, counts,
		 extra, sb_str(&keys));
	snprintf(t[1], TITLE_LEN, "%s: %s%s%s%s%s", label, p, place, counts,
		 extra, sb_str(&few));
	snprintf(t[2], TITLE_LEN, "%s: %s%s%s%s", label, p, place, counts,
		 extra);
	snprintf(t[3], TITLE_LEN, "%s  %s%s%s%s", shrt, base, place, counts,
		 extra);
	snprintf(t[4], TITLE_LEN, "%s  %s\t%s%s", letter, base, place, extra);
	draw_pane_frame_fit(k ? P_STAGED : P_UNSTAGED, v, 5);
	sb_release(&keys);
	sb_release(&few);
}

/* The two diff panes with their frames. */
static void draw_diffs(void)
{
	const char *st = ui.lay.one ? "Diff (staged)" : "Staged";
	const char *c = ui.dp[0].commit ? commit_title() : NULL;
	const char *u;

	u = c ? c : ui.lay.one ? "Diff (unstaged)" : "Unstaged";
	/* zoomed, only the active pane has any rows */
	if (ui.dp[0].h > 0) {
		if (!ui.path)
			draw_pane_frame(P_UNSTAGED, u, NULL);
		else
			diff_frame(0, u, c ? c : "Unstaged", c ? c : "U");
		draw_diff(&ui.dp[0], ui.active == P_UNSTAGED);
	}
	if (ui.dp[1].h > 0) {
		if (!ui.path)
			draw_pane_frame(P_STAGED, st, NULL);
		else
			diff_frame(1, st, "Staged", "S");
		draw_diff(&ui.dp[1], ui.active == P_STAGED);
	}
}

/*
 * The message on the last line, its undo hint whole at its end: the
 * message is cut before it, with a mark.
 */
static void draw_msg_line(void)
{
	int hw = ui.msg.hint[0] ? (int)text_cols(ui.msg.hint) : 0;
	int w, n;

	if (hw > COLS / 2)
		hw = 0;
	w = COLS - hw;
	if (ui.msg.err)
		attron(role_attr(C_ERR) | A_BOLD);
	n = puts_at(LINES - 1, 0, w, ui.msg.text);
	mark_more_right(LINES - 1, 0, w, (int)text_cols(ui.msg.text));
	attroff(role_attr(C_ERR) | A_BOLD);
	if (hw)
		puts_at(LINES - 1, n, hw, ui.msg.hint);
}

void draw(void)
{
	int i;

	if (too_small()) {
		erase();
		attron(A_BOLD);
		puts_at(0, 0, COLS, "terminal too small");
		attroff(A_BOLD);
		if (LINES > 1) {
			char buf[64];

			snprintf(buf, sizeof(buf), "need %dx%d, have %dx%d",
				 MIN_COLS, MIN_LINES, COLS, LINES);
			puts_at(1, 0, COLS, buf);
		}
		if (LINES > 2)
			puts_keys(2, 0, COLS, "{quit}: quit");
		refresh();
		return;
	}
	layout();
	erase();
	/* the title stops before the labels on its right */
	i = 9;
	if (ui.signoff && COLS > 50)
		i = 19;
	if (untracked_scan_running(&ui.uscan) && COLS > 40)
		i = 39;
	draw_header(COLS - 1 - i);
	attron(A_DIM);
	if (untracked_scan_running(&ui.uscan) && COLS > 40)
		puts_at(0, COLS - 38, 19, "scanning untracked");
	if (ui.signoff && COLS > 50)
		puts_at(0, COLS - 18, 9, "sign-off");
	puts_at(0, COLS - 8 > 0 ? COLS - 8 : 0, 8, "?:help");
	attroff(A_DIM);
	attroff(role_attr(C_TITLE) | A_BOLD);

	if (ui.lay.files_h > 0)
		draw_files();
	draw_series();
	if (ui.lay.msg_box)
		draw_message();
	draw_diffs();

	attron(role_attr(C_STATUS));
	fill_line(LINES - 2, 0, COLS);
	if (ui.lay.resizing) {
		puts_keys(LINES - 2, 1, COLS - 2,
			  ui.lay.stacked ?
				  "RESIZE  {down}/{up}: move the divider  "
				  "{next-pane}: another pane  =: default  "
				  "Enter: done" :
				  "RESIZE  {scroll-left}/{scroll-right}: "
				  "narrower/wider  {down}/{up}: move the "
				  "divider  {next-pane}: another pane  =: "
				  "default  Enter: done");
	} else if (ui.st.head[0] && !ui.place.on) {
		/* placing names no commit: HEAD is where it would go */
		struct strbuf sb = STRBUF_INIT;

		status_text(COLS - 2, &sb);
		puts_at(LINES - 2, 1, COLS - 2, sb.buf);
		sb_release(&sb);
	} else if (!worktree_items() && !ui.place.on) {
		char hint[64], line[96];

		snprintf(line, sizeof(line), "Nothing to stage%s%s",
			 split_hint(hint, sizeof(hint)) ? " \xe2\x80\x94 " : "",
			 split_hint(hint, sizeof(hint)) ? hint : "");
		puts_keys(LINES - 2, 1, COLS - 2, line);
	} else {
		char hint[160];

		status_hint(hint, sizeof(hint));
		puts_at(LINES - 2, 1, COLS - 2, hint);
	}
	attroff(role_attr(C_STATUS));
	if (ui.msg.box) {
		draw_msg_box();
	} else if (ui.msg.text[0]) {
		draw_msg_line();
	}
	if (!draw_held)
		refresh();
}

void draw_under(void)
{
	draw_held = true;
	draw();
	draw_held = false;
}

/*
 * The range, newest first, the work tree (own) and then the commits, with
 * a divider where the upstream starts and M on merges. The cursor is the
 * commit shown.
 */
