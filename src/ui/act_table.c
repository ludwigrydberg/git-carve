// SPDX-License-Identifier: MIT
/*
 * What each action does, the table handle_key runs them from. Most actions
 * are a few lines that call the others, and the file stays one table.
 */
#include "ui/act_table.h"
#include "ui/actions/confirm.h"
#include "base/statemark.h"
#include "base/testpoint.h"
#include "base/carvelock.h"
#include "ui/ui_int.h"
#include "ui/view/dcache.h"
#include "ui/view/state.h"
#include "ui/base/term.h"
#include "shared/opstate.h"
#include "ops/ask.h"
#include "ops/undo.h"
#include "ui/actions/act_stage.h"
#include "ui/actions/act_edit.h"
#include "ui/actions/act_open.h"
#include "ui/actions/act_squash.h"
#include "ui/actions/act_reorder.h"
#include "ops/reorder.h"
#include "ui/actions/act_trailer.h"
#include "ui/view/sview.h"
#include "ui/actions/act_commit.h"
#include "ui/actions/act_search.h"
#include "ui/actions/act_series.h"
#include "ui/base/msg.h"
#include "ui/actions/nav.h"
#include "ui/actions/act_pane.h"
#include "ui/view/dpload.h"
#include "ui/view/dview.h"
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

/* Reload both diffs. Each keeps its cursor on the same line (dview.c). */
static void reload_view(void)
{
	ui.hits_valid = false;
	dp_load(&ui.dp[0], ui.path, false);
	dp_load(&ui.dp[1], ui.path, true);
	ui.dp[0].ranging = ui.dp[1].ranging = false;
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
	if (act != ACT_IGNORE_WS) {
		dview_show_hunk(&ui.dp[0]);
		dview_show_hunk(&ui.dp[1]);
	}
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
 * Where the line and file keys act, as their handlers decide it: with no
 * diff pane active (the Files pane, or the Series pane on the work tree
 * row) on the file of the Files cursor. undo_op asks the same, so that
 * what is recorded cannot part from what is done.
 */
static bool on_file_row(void)
{
	return !active_dp();
}

/*
 * A key that moves lines or files, on a commit of the Series pane. It
 * has nothing to act on there (the commit's lines and files are in the
 * Diff and Files panes) and is refused, where the Files cursor would
 * otherwise reach the work tree's file of that name.
 */
static bool series_commit_key(enum action act)
{
	return ui.active == P_SERIES && ui.ccommit &&
	       (act == ACT_STAGE || act == ACT_DISCARD || act == ACT_FIXUP ||
		act == ACT_OURS);
}

/*
 * The operation an action is where the cursor is (one of the CLI's
 * commands), or OPER_NONE for actions that change nothing.
 */
static enum op_id undo_op(enum action act)
{
	if (act == ACT_TRAILERS || (act == ACT_THEIRS && !t_takes_side()))
		return OPER_TRAILER;
	/*
	 * e on a commit of the Series pane rewords it, on the work tree row
	 * it writes the message
	 */
	if (ui.active == P_SERIES && act == ACT_EDIT)
		return ui.ccommit ? OPER_REWORD : OPER_NONE;
	/* Enter there goes to the commit, R works in Files only */
	if ((ui.active == P_SERIES &&
	     (act == ACT_STAGE_FILE || act == ACT_REMOVE)) ||
	    series_commit_key(act))
		return OPER_NONE;
	switch (act) {
	case ACT_REMOVE:
		return OPER_REMOVE;
	case ACT_STAGE:
	case ACT_STAGE_FILE:
		if (browse_commit())
			return OPER_MOVE;
		if (on_file_row())
			return ui.fcur < ui.nitems && ui.items[ui.fcur].sec ==
							      SEC_STAGED ?
				       OPER_UNSTAGE_FILE :
				       OPER_STAGE_FILE;
		return ui.active == P_STAGED ? OPER_UNSTAGE : OPER_STAGE;
	case ACT_DISCARD:
		if (browse_commit())
			return OPER_DROP;
		return on_file_row() ? OPER_DISCARD_FILE : OPER_DISCARD;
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
	case ACT_SIGNOFF_SERIES:
		return OPER_SIGNOFF;
	case ACT_SQUASH_INTO:
		return OPER_SQUASH_INTO;
	case ACT_DROP_COMMIT:
		return OPER_DROP_COMMIT;
	case ACT_MOVE_COMMIT:
		return OPER_MOVE_COMMIT;
	case ACT_REWORD:
		return OPER_REWORD;
	case ACT_ABORT:
		return OPER_ABORT;
	default:
		return OPER_NONE;
	}
}

/*
 * The files an action that changes the work tree may change, saved for
 * its undo: those of the commit a drop-commit takes, else the file shown.
 */
static int capture_files(enum op_id id, struct undo_state *ub)
{
	const struct file_status *f = cur_fs();
	const char *p[2] = { ui.path, f ? f->from_y : NULL };
	struct argv cp = ARGV_INIT;
	int rc = 0;

	if (id == OPER_DROP_COMMIT) {
		if (ui.ccommit && !commit_paths(ui.r, ui.ccommit, &cp) && cp.n)
			rc = undo_capture_files(ui.r, ub,
						(const char *const *)cp.v, cp.n,
						true);
		argv_clear(&cp);
		return rc;
	}
	if (!ui.path)
		return 0;
	return undo_capture_files(ui.r, ub, p, p[1] ? 2 : 1, true);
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
	if (ui.active == P_SERIES && ui.nsmarks) {
		smarks_clear();
		set_msg(false, "marks cleared");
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
	[ACT_RESIZE] = act_resize,
	[ACT_MESSAGE_PANE] = do_message_pane,
	[ACT_ZOOM] = act_zoom,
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
	[ACT_SIGNOFF_SERIES] = act_signoff_series,
	[ACT_TRAILERS] = act_trailers,
	[ACT_SQUASH_INTO] = act_squash_into,
	[ACT_DROP_COMMIT] = act_drop_commit,
	[ACT_MOVE_COMMIT] = act_move_commit,
	[ACT_NEXT_PANE] = do_pane,
	[ACT_PANE_SERIES] = act_focus_key,
	[ACT_PANE_MESSAGE] = act_focus_key,
	[ACT_PANE_DIFF] = act_focus_key,
	[ACT_PANE_FILES] = act_focus_key,
	[ACT_LAST_PANE] = act_focus_key,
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
	[ACT_SHOW_WS] = act_show_ws,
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
	[ACT_OPEN_WHOLE] = act_open_whole,
	[ACT_OURS] = act_take_ours,
	[ACT_THEIRS] = act_theirs_or_trailers,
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
	if (ui.active == P_MESSAGE && message_pane_key(act))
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
	    act == ACT_OURS) {
		set_msg(true,
			"on a commit's lines: {stage} takes them out to the "
			"work tree, {discard} drops them, {fixup-to} moves "
			"them, {edit} edits them");
		return true;
	}
	if (series_commit_key(act)) {
		set_msg(true, "a commit's lines and files move from the Diff "
			      "and Files panes, not from the Series pane");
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

/*
 * The keys whose handlers can change the index, HEAD or the work tree.
 * Without an undo operation they still take the lock, and with the test
 * flag check-undo a change they make is reported, so that a case
 * undo_op misses shows instead of going past undo.
 */
static bool may_change(enum action act)
{
	return act == ACT_STAGE || act == ACT_STAGE_FILE ||
	       act == ACT_DISCARD || act == ACT_FIXUP || act == ACT_REMOVE ||
	       (act == ACT_EDIT && (ui.ccommit || commit_lines()));
}

/* Whether act changes the repository: an operation, or one without undo. */
static bool changes_repo(enum action act, const char *op)
{
	return op || may_change(act) || act == ACT_UNDO || act == ACT_OURS ||
	       act == ACT_THEIRS || act == ACT_IGNORE || act == ACT_FINISH;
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
		if (op_table[id].undo == UNDO_WORKTREE &&
		    capture_files(id, &ub)) {
			msg_repo_err();
			undo_state_release(&ub);
			free(what);
			if (locked)
				carve_unlock(ui.r);
			return true;
		}
		undo_txn_expect(ui.r, &ub, op);
	}
	if (act == ACT_QUIT) {
		quit = !((ui.split.active || ui.series.op != OP_NONE) &&
			 !confirm(ASK_QUIT_IN_PROGRESS));
	} else if (act < NACTIONS && action_fn[act]) {
		size_t was = 0, is = 0;
		char *mark = !op && may_change(act) && test_flag("check-undo") ?
				     repo_state_mark(ui.r, ui.path, &was) :
				     NULL;

		ui.in_action = locked;
		action_fn[act]();
		ui.in_action = false;
		if (mark) {
			char *now = repo_state_mark(ui.r, ui.path, &is);

			/* the status of -z has NULs, compared whole */
			if (was != is || memcmp(mark, now, is))
				fprintf(stderr,
					"check-undo: %s changed the repository "
					"without an undo entry\n",
					actions[act].name);
			free(now);
			free(mark);
		}
	} else if (c == KEY_DOWN || c == KEY_UP) {
		/* arrows always move, whatever the key map says */
		move_cursor(c == KEY_DOWN ? 1 : -1);
	}
	if (op) {
		bool st = status_still();

		if (!ui.declined && undo_txn_take(ui.r, &ub))
			undo_end(ui.r, &ub, op, what);
		else
			undo_state_release(&ub);
		msg_undo_hint();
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
