// SPDX-License-Identifier: MIT
/*
 * A whole commit of the Series pane dropped or moved (ops/reorder.h): the
 * commit moved through the series shown until it is where it goes, the
 * question with the series as it will be, and the rewrite.
 */
#include "ui/actions/act_reorder.h"
#include "ui/actions/confirm.h"
#include "ops/ask.h"
#include "ops/reorder.h"
#include "ops/series.h"
#include "ui/actions/overlay.h"
#include "ui/base/input.h"
#include "ui/base/msg.h"
#include "ui/base/term.h"
#include "ui/draw/draw.h"
#include "ui/draw/layout.h"
#include "ui/view/sview.h"
#include "ui/view/state.h"
#include "base/catfile.h"

#include <string.h>

/*
 * The row of the commit at the cursor among ui.sv.ids, or -1 with the
 * reason said.
 */
static long commit_row(const char *key)
{
	size_t off = ui.sv.own ? 1 : 0, row;

	if (ui.split.active || ui.series.op != OP_NONE) {
		set_msg(true, BUSY_FIRST);
		return -1;
	}
	if (ui.active != P_SERIES || !ui.sv.own) {
		set_msg(true,
			"%s works in the Series pane, on a commit of "
			"HEAD's series",
			key);
		return -1;
	}
	if (ui.sv.sel < off || !ui.ccommit) {
		set_msg(true, "the work tree is no commit: go to one with j "
			      "and k");
		return -1;
	}
	/* never a choice between the cursor and the marks */
	if (ui.nsmarks) {
		set_msg(true,
			"%zu commit%s marked: %s takes one commit, {clear} "
			"clears the marks",
			ui.nsmarks, ui.nsmarks == 1 ? "" : "s", key);
		return -1;
	}
	row = ui.sv.sel - off;
	if (ui.sv.bounded && row >= ui.sv.inrange) {
		set_msg(true, PUBLISHED_ROW, ui.sv.ids[row],
			ui.sv.base_name ? ui.sv.base_name : "below the series");
		return -1;
	}
	return (long)row;
}

/*
 * The question, its first line above the series as it will be, which
 * the movement keys scroll, then the rewrite.
 */
static void run_reorder(const char *id, const char *onto)
{
	struct strbuf q = STRBUF_INIT, msg = STRBUF_INIT;
	struct argv rows = ARGV_INIT;
	char *nl, *line, *next;
	struct reorder p;
	int rc;

	rc = reorder_plan(ui.r, id, onto, &p);
	if (rc == 2) {
		/* where it is: nothing to ask, nothing done */
		set_msg(false, "%s", sb_str(&ui.r->err));
		sb_reset(&ui.r->err);
		ui.declined = true;
		return;
	}
	if (rc) {
		msg_repo_err();
		return;
	}
	reorder_predict(ui.r, &p);
	reorder_question(&p, &q);
	nl = strchr(q.buf, '\n');
	for (line = nl ? nl + 1 : NULL; line && *line; line = next) {
		next = strchr(line, '\n');
		if (next)
			*next++ = '\0';
		argv_push(&rows, line);
	}
	if (nl)
		*nl = '\0';
	if (!confirm_list(q.buf, rows.v, rows.n, NULL)) {
		if (!ui.guard.refused)
			set_msg(false,
				p.drop ? "not dropped" : "nothing moved");
		goto out;
	}
	rc = reorder_run(ui.r, &p, &msg);
	if (rc)
		msg_repo_err();
	else
		set_msg(false, "%s", msg.buf);
	show_warnings();
	reload();
out:
	reorder_release(&p);
	argv_clear(&rows);
	sb_release(&q);
	sb_release(&msg);
}

void act_drop_commit(void)
{
	long row = commit_row("drop-commit");

	if (row < 0)
		return;
	run_reorder(ui.sv.ids[row], NULL);
}

/*
 * The commit at row moved through the series shown with the movement keys,
 * swapping places with its neighbours, until Enter asks about the order
 * shown or Esc gives up. last is the number of commits it can move among.
 * Returns the row it would go to, or -1.
 */
static long place_commit(size_t row, size_t last)
{
	size_t stop = ui.stop, sel = ui.sv.sel;
	struct strbuf hint = STRBUF_INIT;
	bool zoomed = ui.lay.zoom;
	long at = -1;

	/* the Series pane alone from its top, for the commits around it */
	ui.lay.zoom = true;
	ui.stop = 0;
	layout();
	ui.place.on = true;
	ui.place.row = row;
	ui.place.at = row;
	keys_subst(&ui.keys, "{down}/{up} Move   Enter Preview   Esc Cancel",
		   &hint, false);
	for (;;) {
		enum action act;
		int c;

		set_msg(false, "%s", hint.buf);
		draw();
		c = user_key();
		if (c == KEY_RESIZE) {
			layout();
			continue;
		}
		/* a prefix reads its sequence, and Esc after it gives up that */
		act = overlay_action(c);
		if (act == ACT_DOWN || c == KEY_DOWN) {
			if (ui.place.at + 1 < last)
				ui.place.at++;
		} else if (act == ACT_UP || c == KEY_UP) {
			if (ui.place.at)
				ui.place.at--;
		} else if (act == ACT_TOP) {
			ui.place.at = 0;
		} else if (act == ACT_BOTTOM) {
			ui.place.at = last - 1;
		} else if (act == ACT_STAGE_FILE || c == '\n' || c == '\r' ||
			   c == KEY_ENTER) {
			at = (long)ui.place.at;
			break;
		} else if (c == 27 || act == ACT_CLEAR || act == ACT_QUIT) {
			break;
		}
	}
	ui.place.on = false;
	ui.lay.zoom = zoomed;
	ui.sv.sel = sel;
	ui.stop = stop;
	layout();
	msg_clear();
	sb_release(&hint);
	return at;
}

/*
 * The commit the one moved goes on top of when it is at row at: the one
 * below it in the series shown, below the last the parent of the series.
 * NULL with a message when there is none.
 */
static char *place_onto(size_t at, size_t last)
{
	size_t below = at + 1 < last ? sv_place_index(at + 1) : last;
	struct strbuf spec = STRBUF_INIT;
	char *onto;

	if (below < ui.sv.n)
		return xstrdup(ui.sv.ids[below]);
	sb_addf(&spec, "%s^", ui.sv.ids[ui.sv.n - 1]);
	onto = repo_rev(ui.r, spec.buf);
	sb_release(&spec);
	if (!onto)
		set_msg(true, "no commit below the series");
	return onto;
}

void act_move_commit(void)
{
	long row = commit_row("move-commit"), at;
	char *id, *onto = NULL;
	size_t last;

	if (row < 0)
		return;
	/* all of the series, for the commit to reach its start */
	sv_load_range();
	last = ui.sv.bounded ? ui.sv.inrange : ui.sv.n;
	id = xstrdup(ui.sv.ids[row]);
	at = place_commit((size_t)row, last);
	if (at < 0 || at == row) {
		/* back where it was: nothing to ask */
		ui.declined = true;
		set_msg(false, "nothing moved");
	} else {
		/* the order shown while placing, for the commit below it */
		ui.place.row = (size_t)row;
		ui.place.at = (size_t)at;
		ui.place.on = true;
		onto = place_onto((size_t)at, last);
		ui.place.on = false;
		if (onto)
			run_reorder(id, onto);
	}
	free(onto);
	free(id);
}
