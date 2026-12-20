// SPDX-License-Identifier: MIT
/*
 * A whole commit of the Series pane dropped or moved (ops/reorder.h): the
 * marker that shows where it goes, the question with the series as it
 * will be, and the rewrite.
 */
#include "ui/actions/act_reorder.h"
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

/* What the marker says while it is where the commit is. */
#define PLACE_HERE "%.7s is here: move the marker where it goes"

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
	if (!confirm_list(q.buf, rows.v, rows.n, "yes", NULL)) {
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
 * The marker of where the commit goes, moved with the movement keys until
 * Enter places it or Esc gives up. Returns the gap, or -1.
 */
static long place_marker(size_t row)
{
	size_t last = ui.sv.bounded ? ui.sv.inrange : ui.sv.n;
	bool zoomed = ui.lay.zoom;
	long gap = -1;

	/* the Series pane alone from its top, for the commits around it */
	ui.lay.zoom = true;
	ui.stop = 0;
	layout();
	ui.place.on = true;
	ui.place.row = row;
	ui.place.gap = row;
	for (;;) {
		enum action act;
		int c;

		if (ui.place.gap == row || ui.place.gap == row + 1)
			set_msg(false, PLACE_HERE, ui.sv.ids[row]);
		else
			set_msg(false, "Enter moves %.7s to the marker",
				ui.sv.ids[row]);
		draw();
		c = user_key();
		if (c == KEY_RESIZE) {
			layout();
			continue;
		}
		act = overlay_action(c);
		if (act == ACT_DOWN || c == KEY_DOWN) {
			if (ui.place.gap < last)
				ui.place.gap++;
		} else if (act == ACT_UP || c == KEY_UP) {
			if (ui.place.gap)
				ui.place.gap--;
		} else if (act == ACT_TOP) {
			ui.place.gap = 0;
		} else if (act == ACT_BOTTOM) {
			ui.place.gap = last;
		} else if (act == ACT_STAGE_FILE || c == '\n' || c == '\r' ||
			   c == KEY_ENTER) {
			gap = (long)ui.place.gap;
			break;
		} else if (c == 27 || act == ACT_CLEAR || act == ACT_QUIT) {
			break;
		}
	}
	ui.place.on = false;
	ui.lay.zoom = zoomed;
	layout();
	msg_clear();
	return gap;
}

void act_move_commit(void)
{
	long row = commit_row("move-commit"), gap;
	char *id, *onto = NULL;

	if (row < 0)
		return;
	/* all of the series, for the marker to reach its start */
	sv_load_range();
	id = xstrdup(ui.sv.ids[row]);
	gap = place_marker((size_t)row);
	if (gap < 0) {
		ui.declined = true;
		set_msg(false, "nothing moved");
	} else if ((size_t)gap < ui.sv.n) {
		/* on top of the commit below the marker */
		run_reorder(id, ui.sv.ids[gap]);
	} else {
		/* below the last: the start of the series */
		struct strbuf spec = STRBUF_INIT;

		sb_addf(&spec, "%s^", ui.sv.ids[ui.sv.n - 1]);
		onto = repo_rev(ui.r, spec.buf);
		sb_release(&spec);
		if (onto)
			run_reorder(id, onto);
		else
			set_msg(true, "no commit below the series");
	}
	free(onto);
	free(id);
}
