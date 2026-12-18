// SPDX-License-Identifier: MIT
/* Drawing the screen, from the panes and what surrounds them. */
#include "ui/draw/draw.h"
#include "ui/ui_int.h"
#include "base/spawn.h"
#include "ui/base/text.h"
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

/*
 * The titles of the two diff panes after their names: the path ("old ->
 * new" for a rename), the view options when not the defaults, the marks,
 * and where the file is among those of its section.
 */
static void diff_titles(char pth[2][TITLE_LEN])
{
	const struct file_status *f = cur_fs();
	char opt[64] = "";
	int k, n = 0;

	if (ui.dopts.context != 3)
		n = snprintf(opt, sizeof(opt), " -U%d", ui.dopts.context);
	snprintf(opt + n, sizeof(opt) - (size_t)n, "%s%s",
		 ui.dopts.function_context ? " -W" : "",
		 ui.dopts.ignore_ws ? " -w (view only)" : "");
	for (k = 0; k < 2; k++) {
		const char *from = !f ? NULL : k ? f->from_x : f->from_y;

		snprintf(pth[k], TITLE_LEN, "%s%s%s%s%s%s", from ? from : "",
			 from ? " -> " : "", ui.path ? ui.path : "",
			 *opt ? "  [" : "", *opt ? opt + 1 : "",
			 *opt ? "]" : "");
		/* how many lines are marked, whatever is on screen */
		if (ui.dp[k].nmarked) {
			size_t l = strlen(pth[k]);

			snprintf(pth[k] + l, TITLE_LEN - l, "  [%zu marked]",
				 ui.dp[k].nmarked);
		}
	}
	for (k = 0; k < 2; k++) {
		size_t l = strlen(pth[k]), at, of;
		enum sec sec = k	       ? SEC_STAGED :
			       ui.dp[0].commit ? SEC_COMMIT :
						 SEC_UNSTAGED;

		/* where the file is among those of its section */
		if (file_place(sec, &at, &of) && of > 1)
			l += (size_t)snprintf(pth[k] + l, TITLE_LEN - l,
					      "  file %zu/%zu", at, of);
		snprintf(pth[k] + l, TITLE_LEN - l, "%s%s",
			 ui.all_files ? "  [all files]" : "",
			 ui.lay.zoom ? "  [zoom]" : "");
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
	{
		char pth[2][TITLE_LEN];

		diff_titles(pth);
		if (ui.lay.msg_h)
			draw_message();
		/* zoomed, only the active pane has any rows */
		if (ui.dp[0].h > 0) {
			draw_pane_frame(P_UNSTAGED,
					ui.dp[0].commit ? commit_title() :
					ui.lay.one	? "Diff (unstaged)" :
							  "Unstaged",
					ui.path ? pth[0] : NULL);
			draw_diff(&ui.dp[0], ui.active == P_UNSTAGED);
		}
		if (ui.dp[1].h > 0) {
			draw_pane_frame(P_STAGED,
					ui.lay.one ? "Diff (staged)" : "Staged",
					ui.path ? pth[1] : NULL);
			draw_diff(&ui.dp[1], ui.active == P_STAGED);
		}
	}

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
	} else if (ui.st.head[0]) {
		struct strbuf sb = STRBUF_INIT;

		status_text(COLS - 2, &sb);
		puts_at(LINES - 2, 1, COLS - 2, sb.buf);
		sb_release(&sb);
	} else if (!worktree_items()) {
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
