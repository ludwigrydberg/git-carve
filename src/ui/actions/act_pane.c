// SPDX-License-Identifier: MIT
/*
 * The keys of the panes, numbered as tmux numbers its panes: 1 Series,
 * 2 Message, 3 the diff and 4 Files, and ` the pane before. A zoom stays,
 * and shows the pane gone to. And what keys do in the Message pane.
 */
#include "ui/actions/act_pane.h"
#include "ui/base/msg.h"
#include "ui/draw/layout.h"
#include "ui/view/focus.h"
#include "ui/view/sview.h"
#include "ui/view/state.h"
#include "ui/actions/act_commit.h"
#include "ui/actions/act_series.h"

/* 3: the diff pane, and from one diff pane the other. */
static void focus_diff(void)
{
	bool in_diff = ui.active == P_UNSTAGED || ui.active == P_STAGED;

	if (ui.lay.one) {
		/* one diff pane, that of the cursor's section */
		ui.active = one_side() ? P_STAGED : P_UNSTAGED;
		return;
	}
	if (in_diff)
		ui.active = ui.active == P_UNSTAGED ? P_STAGED : P_UNSTAGED;
	else
		ui.active = ui.last_diff;
}

/* 2: the Message pane, with the room to read it. */
static void focus_message(void)
{
	int was = ui.active;

	ui.lay.msg_on = true;
	ui.active = P_MESSAGE;
	layout();
	if (!ui.lay.msg_box) {
		ui.active = was;
		layout();
		set_miss("no room for the Message pane");
	}
}

static void act_focus(enum action act)
{
	switch (act) {
	case ACT_PANE_SERIES:
		if (!series_mode()) {
			set_miss("no Series pane without commits");
			return;
		}
		ui.series_hidden = false;
		ui.active = P_SERIES;
		break;
	case ACT_PANE_MESSAGE:
		focus_message();
		break;
	case ACT_PANE_DIFF:
		focus_diff();
		break;
	case ACT_PANE_FILES:
		ui.active = P_FILES;
		break;
	default:
		if (ui.last_pane < 0 || ui.last_pane == ui.active ||
		    !pane_shown(ui.last_pane)) {
			set_miss("no pane before this one");
			return;
		}
		ui.active = ui.last_pane;
		break;
	}
}

void act_focus_key(void)
{
	act_focus(ui.cur_act);
}

void focus_moved(int before)
{
	if (ui.active == before)
		return;
	ui.last_pane = before;
	if (ui.active == P_UNSTAGED || ui.active == P_STAGED)
		ui.last_diff = ui.active;
}

/* The movement keys scroll the message, e writes it. */
bool message_pane_key(enum action act)
{
	const struct strbuf *m = pane_message();
	size_t n = count_lines(sb_str(m), m->len);
	size_t last = n > (size_t)ui.lay.msg_h ? n - (size_t)ui.lay.msg_h : 0;

	/* the keys of the panes */
	if (act >= ACT_PANE_SERIES && act <= ACT_LAST_PANE)
		return false;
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
	case ACT_ZOOM:
	case ACT_CLEAR:
	case ACT_NONE:
		return false;
	default:
		set_msg(false, "not in the message pane: there {edit} edits "
			       "the message and the movement keys scroll it");
		return true;
	}
}

void act_resize(void)
{
	ui.lay.resizing = true;
	ui.lay.zoom = false;
}

void act_zoom(void)
{
	/* the active pane alone on the screen, or back */
	ui.lay.zoom = !ui.lay.zoom;
	if (ui.lay.zoom)
		set_msg(false, "zoomed in: {zoom} zooms out, "
			       "{next-pane} goes to the next pane");
}

void act_show_ws(void)
{
	ui.lay.show_ws = !ui.lay.show_ws;
	set_msg(false,
		ui.lay.show_ws ? "whitespace shown: a tab as %s, a "
				 "trailing space as %s" :
				 "whitespace not shown",
		ui.cfg.utf8 ? "\xe2\x86\x92" : ">",
		ui.cfg.utf8 ? "\xc2\xb7" : ".");
}
