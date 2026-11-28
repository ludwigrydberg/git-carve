// SPDX-License-Identifier: MIT
/*
 * What each action does, the table handle_key runs them from. Most actions
 * are a few lines that call the others, and the file stays one table.
 */
#include "ui/act_table.h"
#include "base/carvelock.h"
#include "ui/ui_int.h"
#include "ui/view/dcache.h"
#include "ui/view/state.h"
#include "ui/base/term.h"
#include "shared/opstate.h"
#include "ops/undo.h"
#include "ui/actions/act_stage.h"
#include "ui/actions/act_edit.h"
#include "ui/actions/act_commit.h"
#include "ui/actions/act_search.h"
#include "ui/actions/act_series.h"
#include "ui/base/msg.h"
#include "ui/actions/nav.h"
#include "ui/view/dpload.h"
#include "ui/view/items.h"
#include "ui/actions/help.h"
#include "ui/view/focus.h"
#include "ui/view/filestat.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Reload both diffs, keeping each cursor on the same diff line. */
static void reload_view(void)
{
	int i;

	ui.hits_valid = false;

	for (i = 0; i < 2; i++) {
		struct dpane *dp = &ui.dp[i];
		int old_no = 0, new_no = 0;
		size_t k;

		if (dp->fd && dp->cur < dp->nrows &&
		    dp->rows[dp->cur].kind == R_LINE) {
			const struct row *rw = &dp->rows[dp->cur];
			const struct dline *d =
				&dp->fd->hunks[rw->h].lines[rw->j];

			old_no = d->old_no;
			new_no = d->new_no;
		}
		dp_load(dp, ui.path, i == 1);
		dp->ranging = false;
		for (k = 0; (old_no || new_no) && dp->fd && k < dp->nrows;
		     k++) {
			const struct row *rw = &dp->rows[k];
			const struct dline *d;

			if (rw->kind != R_LINE)
				continue;
			d = &dp->fd->hunks[rw->h].lines[rw->j];
			if ((new_no && d->new_no == new_no) ||
			    (!new_no && d->old_no == old_no)) {
				dp->cur = k;
				break;
			}
		}
	}
}

/*
 * +, -, W and w set how much context the diffs show and whether whitespace
 * counts.
 */
static void view_option(enum action act)
{
	switch (act) {
	case ACT_MORE_CONTEXT:
		ui.dopts.context += ui.dopts.context < 10 ? 1 : 10;
		break;
	case ACT_LESS_CONTEXT:
		if (ui.dopts.context > 0)
			ui.dopts.context -= ui.dopts.context <= 10 ? 1 : 10;
		break;
	case ACT_FUNC_CONTEXT:
		ui.dopts.function_context = !ui.dopts.function_context;
		break;
	default:
		ui.dopts.ignore_ws = !ui.dopts.ignore_ws;
		break;
	}
	reload_view();
	set_msg(false, "%d context line%s%s%s", ui.dopts.context,
		ui.dopts.context == 1 ? "" : "s",
		ui.dopts.function_context ? ", whole functions" : "",
		ui.dopts.ignore_ws ? ", whitespace ignored (view only)" : "");
}

static bool browse_commit(void)
{
	return ui.path_commit && ui.ccommit && ui.active != P_STAGED &&
	       ui.active != P_SERIES;
}

/* The lines of a commit shown, not its file list. */
static bool commit_lines(void)
{
	return browse_commit() && ui.active != P_FILES;
}

/*
 * The operation an action is where the cursor is (one of the CLI's
 * commands), or OPER_NONE for actions that change nothing.
 */
static enum op_id undo_op(enum action act)
{
	/* the Series pane only moves */
	if (ui.active == P_SERIES)
		return OPER_NONE;
	switch (act) {
	case ACT_REMOVE:
		return OPER_REMOVE;
	case ACT_STAGE:
	case ACT_STAGE_FILE:
		if (browse_commit())
			return OPER_MOVE;
		if (ui.active == P_FILES)
			return ui.fcur < ui.nitems && ui.items[ui.fcur].sec ==
							      SEC_STAGED ?
				       OPER_UNSTAGE_FILE :
				       OPER_STAGE_FILE;
		return ui.active == P_STAGED ? OPER_UNSTAGE : OPER_STAGE;
	case ACT_DISCARD:
		if (browse_commit())
			return OPER_DROP;
		return ui.active == P_FILES ? OPER_DISCARD_FILE : OPER_DISCARD;
	case ACT_EDIT:
		return commit_lines() ? OPER_EDIT : OPER_NONE;
	case ACT_COMMIT:
		return OPER_COMMIT;
	case ACT_AMEND:
		return OPER_AMEND;
	case ACT_SPLIT:
		return ui.series.op != OP_NONE ? OPER_CONTINUE : OPER_SPLIT;
	case ACT_ABSORB:
		return OPER_ABSORB;
	case ACT_FIXUP:
		return browse_commit() ? OPER_MOVE : OPER_FIXUP_TO;
	case ACT_FIXUP_COMMIT:
	case ACT_AMEND_COMMIT:
		return OPER_FIXUP;
	case ACT_SQUASH:
		return OPER_SQUASH;
	case ACT_REWORD:
		return OPER_REWORD;
	case ACT_ABORT:
		return OPER_ABORT;
	default:
		return OPER_NONE;
	}
}

/*
 * Whether Space in diff pane dp only applies a patch of the selected
 * lines. It does not for a new file, which is made intent-to-add first or
 * put back that way when unstaged, a rename with its move, or a whole-file
 * operation.
 */
static bool pure_line_op(const struct dpane *dp)
{
	const struct file_status *f = cur_fs();

	if (!dp || !dp->fd || dp->too_big || dp->commit || ui.path_commit ||
	    !fdiff_line_ops(dp->fd, NULL) || !f || f->unmerged)
		return false;
	if (dp == &ui.dp[0])
		return !ui.path_untracked && f->y != '?' && !f->from_y;
	return f->x != 'A' && !f->from_x;
}

/*
 * A key in the message pane. The movement keys scroll it and e writes the
 * message. True when it was one of those, or one that does nothing here,
 * which is then said. The keys that work anywhere go on.
 */
static bool message_key(enum action act)
{
	const struct strbuf *m = pane_message();
	size_t n = count_lines(sb_str(m), m->len);
	size_t last = n > (size_t)ui.lay.msg_h ? n - (size_t)ui.lay.msg_h : 0;

	switch (act) {
	case ACT_DOWN:
	case ACT_PAGE_DOWN:
	case ACT_HALF_DOWN:
	case ACT_BOTTOM:
		ui.draft_top = act == ACT_DOWN && ui.draft_top < last ?
				       ui.draft_top + 1 :
				       last;
		return true;
	case ACT_UP:
	case ACT_PAGE_UP:
	case ACT_HALF_UP:
	case ACT_TOP:
		ui.draft_top =
			act == ACT_UP && ui.draft_top ? ui.draft_top - 1 : 0;
		return true;
	case ACT_EDIT:
		/* for a commit shown, a new message for it, as r gives */
		if (ui.ccommit)
			act_reword();
		else
			act_message_edit();
		return true;
	case ACT_NEXT_PANE:
	case ACT_PREV_PANE:
	case ACT_COMMIT:
	case ACT_AMEND:
	case ACT_QUIT:
	case ACT_HELP:
	case ACT_REFRESH:
	case ACT_REPAINT:
	case ACT_SIGNOFF:
	case ACT_UNDO:
	case ACT_SPLIT:
	case ACT_FINISH:
	case ACT_ABORT:
	case ACT_MESSAGE_PANE:
	case ACT_SERIES_PANE:
	case ACT_NEXT_COMMIT:
	case ACT_PREV_COMMIT:
	case ACT_SHOW_COMMIT:
	case ACT_RESIZE:
	case ACT_CLEAR:
	case ACT_NONE:
		return false;
	default:
		set_msg(false, "not in the message pane: there {edit} edits "
			       "the message and the movement keys scroll it");
		return true;
	}
}

static void do_split(void)
{
	/*
	 * s starts a split, and ZZ finishes it and whatever else is in
	 * progress
	 */
	if (ui.split.active)
		set_msg(true, "a split is in progress; {finish} finishes it, "
			      "{abort} gives it up");
	else if (ui.series.op != OP_NONE)
		set_msg(true, OP_BUSY_MSG);
	else
		act_split();
}

static void do_series_pane(void)
{
	ui.series_hidden = !ui.series_hidden;
	if (ui.series_hidden && ui.active == P_SERIES)
		ui.active = P_FILES;
	set_msg(false, ui.series_hidden ?
			       "Series pane hidden: "
			       "{series-pane} shows it, {next-commit} / "
			       "{prev-commit} still move" :
			       "Series pane shown");
}

static void do_message_pane(void)
{
	ui.lay.msg_on = !ui.lay.msg_on;
	if (!ui.lay.msg_on && ui.active == P_MESSAGE)
		ui.active = P_FILES;
	set_msg(false, ui.lay.msg_on ? "message pane shown" :
				       "message pane hidden: {message-pane} "
				       "shows it");
}

static void do_resize(void)
{
	ui.lay.resizing = true;
	ui.lay.zoom = false;
}

static void do_zoom(void)
{
	/* the active pane alone on the screen, or back */
	ui.lay.zoom = !ui.lay.zoom;
	if (ui.lay.zoom)
		set_msg(false, "zoomed in: {zoom} zooms out, "
			       "{next-pane} goes to the next pane");
}

static void do_all_files(void)
{
	ui.all_files = !ui.all_files;
	set_msg(false, ui.all_files ?
			       "all files: moving past the end of a file "
			       "goes on into the next, {next-file} and "
			       "{prev-file} jump from file to file" :
			       "one file at a time");
}

static void do_abort(void)
{
	if (ui.series.op != OP_NONE)
		act_series_abort();
	else
		act_abort();
}

static void do_fixup(void)
{
	if (browse_commit())
		act_commit_move_to();
	else
		act_fixup();
}

static void do_fixup_commit(void)
{
	act_fixup_commit(false);
}

static void do_amend_commit(void)
{
	act_fixup_commit(true);
}

static void do_pane(void)
{
	next_pane(ui.cur_act == ACT_NEXT_PANE ? 1 : -1);
}

static void do_down(void)
{
	move_cursor(1);
}

static void do_up(void)
{
	move_cursor(-1);
}

static void do_page_down(void)
{
	move_cursor(page());
}

static void do_page_up(void)
{
	move_cursor(-page());
}

static void do_half_down(void)
{
	move_cursor(page() / 2 ? page() / 2 : 1);
}

static void do_half_up(void)
{
	move_cursor(-(page() / 2 ? page() / 2 : 1));
}

static void do_top(void)
{
	size_t k;

	move_cursor(-TO_END);
	/* in Files, the first file, and k reaches the section's row */
	if (ui.active == P_FILES && item_is_section(ui.fcur))
		for (k = ui.fcur; k < ui.nitems; k++)
			if (!ui.items[k].header) {
				files_goto(k);
				break;
			}
}

static void do_bottom(void)
{
	move_cursor(TO_END);
}

static void do_view_option(void)
{
	view_option(ui.cur_act);
}

static void do_scroll_left(void)
{
	hscroll(-1);
}

static void do_scroll_right(void)
{
	hscroll(1);
}

static void do_line_down(void)
{
	scroll_view(1);
}

static void do_line_up(void)
{
	scroll_view(-1);
}

static void do_scroll_top(void)
{
	place_cursor(0);
}

static void do_scroll_center(void)
{
	place_cursor(1);
}

static void do_scroll_bottom(void)
{
	place_cursor(2);
}

static void do_screen_top(void)
{
	screen_cursor(0);
}

static void do_screen_middle(void)
{
	screen_cursor(1);
}

static void do_screen_bottom(void)
{
	screen_cursor(2);
}

static void do_line_start(void)
{
	struct dpane *dp = active_dp();

	if (dp)
		dp->hscroll = 0;
	else
		set_msg(false, LINE_SCROLL_MSG);
}

static void do_next_hunk(void)
{
	move_to(1, row_is_hunk, "hunk");
}

static void do_prev_hunk(void)
{
	move_to(-1, row_is_hunk, "hunk");
}

static void do_next_change(void)
{
	move_to(1, row_starts_change, "change");
}

static void do_prev_change(void)
{
	move_to(-1, row_starts_change, "change");
}

static void do_next_file(void)
{
	move_file(1);
}

static void do_prev_file(void)
{
	move_file(-1);
}

static void do_stage(void)
{
	if (browse_commit())
		act_commit_out();
	else
		act_space();
}

static void do_stage_file(void)
{
	if (ui.active == P_SERIES)
		series_goto();
	else if (browse_commit())
		act_commit_out();
	else if (ui.active == P_FILES && ui.fcur < ui.nitems)
		act_file_toggle(ui.items[ui.fcur].sec == SEC_STAGED);
	else
		act_space();
}

static void do_range(void)
{
	struct dpane *dp = active_dp();

	if (dp) {
		dp->ranging = !dp->ranging;
		dp->anchor = dp->cur;
	} else if (ui.active == P_FILES && !ui.path_commit) {
		/* for a range of files Enter and Space take them all */
		ui.franging = !ui.franging;
		ui.fanchor = ui.fcur;
	}
}

static void do_clear(void)
{
	struct dpane *dp = active_dp();
	size_t i;

	/* in the Files pane, its range of files, else its filter */
	if (ui.active == P_FILES && ui.franging) {
		ui.franging = false;
	} else if (ui.active == P_FILES && ui.filter) {
		set_filter(NULL);
		set_msg(false, "filter cleared");
	}
	if (dp) {
		dp->ranging = false;
		for (i = 0; i < dp->nrows; i++)
			dp->rows[i].marked = false;
		dp->nmarked = 0;
	}
}

static void do_search(void)
{
	/* the Files pane filters its list and the diffs search */
	if (ui.active == P_FILES)
		act_filter();
	else
		act_search();
}

static void do_search_next(void)
{
	search_next(1);
}

static void do_search_prev(void)
{
	search_next(-1);
}

/*
 * e edits what the cursor is on. In the Series pane that is a commit's
 * message, or on the work tree row the next commit's.
 */
static void do_edit(void)
{
	if (ui.active == P_SERIES && ui.ccommit)
		act_reword();
	else if (ui.active == P_SERIES)
		act_message_edit();
	else if (commit_lines())
		act_commit_edit();
	else
		act_open_file();
}

static void do_ours(void)
{
	act_resolve(false);
}

static void do_theirs(void)
{
	act_resolve(true);
}

static void do_discard(void)
{
	if (browse_commit())
		act_commit_drop();
	else
		act_discard();
}

static void do_commit(void)
{
	act_commit(false);
}

static void do_amend(void)
{
	act_commit(true);
}

static void do_refresh(void)
{
	/* everything anew, the configuration too */
	reload_full();
	set_msg(false, "refreshed");
}

static void do_signoff(void)
{
	ui.signoff = !ui.signoff;
	set_msg(false, "sign-off %s",
		ui.signoff ? "on: commits get "
			     "Signed-off-by" :
			     "off");
}

static void do_repaint(void)
{
	/* the screen and what it shows, both anew */
	reload_full();
	clearok(curscr, TRUE);
}

/* The help, and then the action chosen in it as if its key was pressed. */
static void act_help(void)
{
	enum action act = help_pick();

	ui.cur_act = act;
	if (act != ACT_NONE && act != ACT_HELP && !handle_action(act, 0))
		ui.help_quit = true;
}

static void (*const action_fn[NACTIONS])(void) = {
	[ACT_SPLIT] = do_split,
	[ACT_SERIES_PANE] = do_series_pane,
	[ACT_RESIZE] = do_resize,
	[ACT_MESSAGE_PANE] = do_message_pane,
	[ACT_ZOOM] = do_zoom,
	[ACT_ALL_FILES] = do_all_files,
	[ACT_NEXT_COMMIT] = act_next_commit,
	[ACT_PREV_COMMIT] = act_prev_commit,
	[ACT_ABORT] = do_abort,
	[ACT_SHOW_COMMIT] = act_show_commit,
	[ACT_FINISH] = act_finish,
	[ACT_ABSORB] = act_absorb,
	[ACT_FIXUP] = do_fixup,
	[ACT_FIXUP_COMMIT] = do_fixup_commit,
	[ACT_AMEND_COMMIT] = do_amend_commit,
	[ACT_SQUASH] = act_squash,
	[ACT_NEXT_PANE] = do_pane,
	[ACT_PREV_PANE] = do_pane,
	[ACT_DOWN] = do_down,
	[ACT_UP] = do_up,
	[ACT_PAGE_DOWN] = do_page_down,
	[ACT_PAGE_UP] = do_page_up,
	[ACT_TOP] = do_top,
	[ACT_BOTTOM] = do_bottom,
	[ACT_MORE_CONTEXT] = do_view_option,
	[ACT_LESS_CONTEXT] = do_view_option,
	[ACT_FUNC_CONTEXT] = do_view_option,
	[ACT_IGNORE_WS] = do_view_option,
	[ACT_SCROLL_LEFT] = do_scroll_left,
	[ACT_SCROLL_RIGHT] = do_scroll_right,
	[ACT_HALF_DOWN] = do_half_down,
	[ACT_HALF_UP] = do_half_up,
	[ACT_LINE_DOWN] = do_line_down,
	[ACT_LINE_UP] = do_line_up,
	[ACT_SCROLL_TOP] = do_scroll_top,
	[ACT_SCROLL_CENTER] = do_scroll_center,
	[ACT_SCROLL_BOTTOM] = do_scroll_bottom,
	[ACT_SCREEN_TOP] = do_screen_top,
	[ACT_SCREEN_MIDDLE] = do_screen_middle,
	[ACT_SCREEN_BOTTOM] = do_screen_bottom,
	[ACT_LINE_START] = do_line_start,
	[ACT_LINE_END] = line_end,
	[ACT_NEXT_HUNK] = do_next_hunk,
	[ACT_PREV_HUNK] = do_prev_hunk,
	[ACT_NEXT_CHANGE] = do_next_change,
	[ACT_PREV_CHANGE] = do_prev_change,
	[ACT_NEXT_FILE] = do_next_file,
	[ACT_PREV_FILE] = do_prev_file,
	[ACT_STAGE] = do_stage,
	[ACT_STAGE_FILE] = do_stage_file,
	[ACT_RANGE] = do_range,
	[ACT_MARK] = act_mark,
	[ACT_MARK_PAIR] = act_mark_pair,
	[ACT_REMOVE] = act_remove,
	[ACT_SELECT_HUNK] = act_select_hunk,
	[ACT_CLEAR] = do_clear,
	[ACT_GOTO] = act_goto,
	[ACT_SEARCH] = do_search,
	[ACT_SEARCH_NEXT] = do_search_next,
	[ACT_SEARCH_LIST] = act_search_list,
	[ACT_SEARCH_PREV] = do_search_prev,
	[ACT_EDIT] = do_edit,
	[ACT_OURS] = do_ours,
	[ACT_THEIRS] = do_theirs,
	[ACT_DISCARD] = do_discard,
	[ACT_COMMIT] = do_commit,
	[ACT_AMEND] = do_amend,
	[ACT_LOAD_DIFF] = act_load_diff,
	[ACT_IGNORE] = act_ignore,
	[ACT_REFRESH] = do_refresh,
	[ACT_SIGNOFF] = do_signoff,
	[ACT_UNDO] = act_undo,
	[ACT_REPAINT] = do_repaint,
	[ACT_REWORD] = act_reword,
	[ACT_HELP] = act_help,
};

/*
 * Whether an action is answered before it runs, with a message or by the
 * Untracked row folding. Returns true when it is done with.
 */
static bool action_intercepted(enum action act, const struct dpane *dp)
{
	if (ui.active == P_MESSAGE && message_key(act))
		return true;
	/*
	 * a view that ignores whitespace cannot be applied, no line
	 * operations
	 */
	if (dp && dp->fd && dp->fd->view_only &&
	    (act == ACT_STAGE || act == ACT_STAGE_FILE || act == ACT_DISCARD ||
	     act == ACT_FIXUP || (act == ACT_EDIT && commit_lines()))) {
		set_msg(true,
			"whitespace is ignored in this view; {ignore-whitespace} turns line "
			"operations back on");
		return true;
	}
	/*
	 * On a commit of the Series pane its lines move (Space, d, f), and
	 * the rest has nothing to do there.
	 */
	if (ui.path_commit && ui.active != P_STAGED && ui.active != P_SERIES &&
	    (act == ACT_OURS || act == ACT_THEIRS)) {
		set_msg(true,
			"on a commit's lines: {stage} takes them out to the "
			"work tree, {discard} drops them, {fixup-to} moves "
			"them, {edit} edits them");
		return true;
	}
	/*
	 * on the Untracked section's row Enter and l unfold it and h folds
	 * it, while Space stages all of it
	 */
	if (ui.active == P_FILES && item_is_fold(ui.fcur) && !ui.franging &&
	    (act == ACT_STAGE_FILE || act == ACT_SCROLL_RIGHT ||
	     act == ACT_SCROLL_LEFT)) {
		fold_untracked(act == ACT_SCROLL_RIGHT ? 1 :
			       act == ACT_SCROLL_LEFT  ? -1 :
							 0);
		return true;
	}
	return false;
}

/* Whether act changes the repository: an operation, or one without undo. */
static bool changes_repo(enum action act, const char *op)
{
	return op || act == ACT_UNDO || act == ACT_OURS || act == ACT_THEIRS ||
	       act == ACT_IGNORE || act == ACT_FINISH;
}

bool handle_action(enum action act, int c)
{
	struct dpane *dp = active_dp();
	struct undo_state ub = { 0 };
	const char *op = NULL;
	bool quit = false;
	char *what = NULL;
	enum op_id id;
	bool locked;

	if (action_intercepted(act, dp))
		return true;
	id = undo_op(act);
	if (op_table[id].undo != UNDO_NONE)
		op = op_table[id].name;
	/* one operation of git carve at a time (carvelock.h) */
	locked = changes_repo(act, op);
	if (locked && carve_lock(ui.r, op ? op : actions[act].name)) {
		msg_repo_err();
		return true;
	}
	if (op) {
		/*
		 * a line stage or unstage and nothing else is kept as its
		 * patch
		 */
		ub.as_patch = act == ACT_STAGE && pure_line_op(dp);
		undo_begin(ui.r, &ub, op);
		what = xstrdup(ui.path ? ui.path : "");
		/* it changes the work tree, save the file first */
		if (op_table[id].undo == UNDO_WORKTREE && ui.path) {
			const struct file_status *f = cur_fs();
			const char *p[2] = { ui.path, f ? f->from_y : NULL };

			if (undo_capture_files(ui.r, &ub, p, p[1] ? 2 : 1,
					       true)) {
				msg_repo_err();
				undo_state_release(&ub);
				free(what);
				if (locked)
					carve_unlock(ui.r);
				return true;
			}
		}
		undo_txn_expect(ui.r, &ub, op);
	}
	if (act == ACT_QUIT) {
		quit = !((ui.split.active || ui.series.op != OP_NONE) &&
			 !confirm("An operation is in progress; quit anyway? "
				  "(it stays in progress) [y/N] "));
	} else if (act < NACTIONS && action_fn[act]) {
		ui.in_action = locked;
		action_fn[act]();
		ui.in_action = false;
	} else if (c == KEY_DOWN || c == KEY_UP) {
		/* arrows always move, whatever the key map says */
		move_cursor(c == KEY_DOWN ? 1 : -1);
	}
	if (op) {
		bool st = status_still();

		if (undo_txn_take(ui.r, &ub))
			undo_end(ui.r, &ub, op, what);
		else
			undo_state_release(&ub);
		repo_txn_forget(ui.r);
		free(what);
		show_warnings();
		/* undo's write-tree saves the index's tree cache, no change */
		if (st)
			status_restamp();
	}
	if (locked)
		carve_unlock(ui.r);
	if (ui.dc_vouched)
		dcache_restamp();
	ui.dc_vouched = false;
	return !quit;
}
