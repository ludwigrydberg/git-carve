// SPDX-License-Identifier: MIT
/*
 * Squash into: commits marked in the Series pane (m), or the one under the
 * cursor, squashed into an older commit picked from a list (gs).
 */
#include "ui/actions/act_squash.h"
#include "ui/actions/confirm.h"
#include "ops/trailer.h"
#include "ui/ui_int.h"
#include "ui/view/state.h"
#include "ui/view/sview.h"
#include "ui/base/term.h"
#include "ui/base/msg.h"
#include "ui/actions/nav.h"
#include "ui/actions/overlay.h"
#include "ui/actions/rewrite.h"
#include "ops/squash.h"
#include "ops/ask.h"
#include "shared/message.h"
#include "shared/opstate.h"
#include "base/config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The message of a squash, chosen after its yes. Enter gives it up. */
#define SQUASH_CHOICE "Which message does the squashed commit get?"
#define SQUASH_CHOICE_KEYS                                     \
	"e Edit combined message    k Keep target message    " \
	"Esc Cancel squash"
#define SQUASH_CHOICE_SHORT "e edit   k keep   Esc cancel"

/* The commit of the Series pane's cursor row, NULL on the work tree. */
static const char *cursor_commit(void)
{
	return sv_commit(ui.sv.sel);
}

void act_series_mark(void)
{
	const char *id = cursor_commit();

	if (!id) {
		set_msg(false, "{mark} marks commits");
		return;
	}
	smark_toggle(id);
	sv_select((long)ui.sv.sel + 1);
	set_msg(false, "%zu commit%s marked: {squash-into} squashes them",
		ui.nsmarks, ui.nsmarks == 1 ? "" : "s");
}

/*
 * The commits chosen, oldest first: the marked ones of the series, or
 * the cursor's. *oldest is the row of the oldest in ui.sv.ids. NULL with
 * the reason shown when there is none.
 */
static const char **chosen(size_t *n, size_t *oldest, const char *none)
{
	const char **v = xcalloc(ui.sv.n + 1, sizeof(*v));
	const char *cur = cursor_commit();
	const struct sview *s = &ui.sv;
	size_t k;

	*n = 0;
	for (k = s->inrange; k-- > 0;)
		if (ui.nsmarks ? smark_has(s->ids[k]) :
				 cur && !strcmp(s->ids[k], cur)) {
			if (!*n)
				*oldest = k;
			v[(*n)++] = s->ids[k];
		}
	if (!*n) {
		struct strbuf t = STRBUF_INIT;

		/* {action} in none becomes its key */
		keys_subst(&ui.keys,
			   ui.nsmarks ?
				   "the marked commits are not in the series" :
				   none,
			   &t, false);
		set_msg(true, "%s", t.buf);
		sb_release(&t);
		free(v);
		return NULL;
	}
	return v;
}

/*
 * The message for the result made of all the messages, edited in the
 * editor, into *out. Returns 0, or -1 when it is empty or the editor
 * failed (said).
 */
static int edit_message(const struct squash_plan *p, struct strbuf *out)
{
	struct strbuf all = STRBUF_INIT, text = STRBUF_INIT;
	char *path = carve_path(ui.r, "squash-into-msg");
	int rc = -1;

	if (squash_into_message(ui.r, p, &all) ||
	    write_file(path, all.buf, all.len)) {
		msg_repo_err();
		goto out;
	}
	suspend_curses();
	rc = run_editor(ui.r, path, 0);
	resume_curses();
	if (rc || read_file(path, &text)) {
		msg_repo_err();
		rc = -1;
		goto out;
	}
	/* a line of the messages that starts with # is no comment */
	message_strip(sb_str(&text), message_comment_char(ui.r, all.buf), out);
	if (!out->len) {
		set_msg(false, "not squashed: the message is empty");
		rc = -1;
	}
out:
	unlink(path);
	free(path);
	sb_release(&all);
	sb_release(&text);
	return rc;
}

/* The list of older commits, and the index of the one picked, or -1. */
static long pick_target(size_t n, size_t oldest)
{
	const struct sview *s = &ui.sv;
	size_t k, nl = 0;
	char **lines;
	char t[96];
	long pick;

	if (oldest + 1 >= s->inrange) {
		set_msg(true, "no older commit of the series to squash into");
		return -1;
	}
	lines = xcalloc(s->inrange, sizeof(*lines));
	for (k = oldest + 1; k < s->inrange; k++) {
		struct strbuf l = STRBUF_INIT;
		char lab[32];

		sv_label(k, lab, sizeof(lab));
		sb_addf(&l, "  %-5s %s", lab, s->lines[k]);
		lines[nl++] = sb_detach(&l);
	}
	snprintf(t, sizeof(t), "Squash %zu commit%s into which commit?", n,
		 n == 1 ? "" : "s");
	pick = pick_list(t, lines, nl, 0, NULL);
	for (k = 0; k < nl; k++)
		free(lines[k]);
	free(lines);
	return pick < 0 ? -1 : (long)(oldest + 1) + pick;
}

void act_squash_into(void)
{
	struct strbuf msg = STRBUF_INIT, done = STRBUF_INIT;
	size_t n = 0, oldest = 0;
	const char **ids = NULL;
	struct squash_plan p;
	int rc, yes;
	long t;

	if (ui.split.active || ui.series.op != OP_NONE) {
		set_msg(true, OP_BUSY_MSG);
		return;
	}
	if (ui.active != P_SERIES) {
		set_msg(true, "in the Series pane: {squash-into} squashes the "
			      "marked commits or the one under the cursor");
		return;
	}
	if (!ui.sv.own) {
		set_msg(true, "squash into works on the series of HEAD");
		return;
	}
	/* every commit of the range, not just those the pane has shown */
	sv_load_range();
	ids = chosen(&n, &oldest,
		     "on a commit of the series: {squash-into} squashes it");
	if (!ids)
		return;
	t = pick_target(n, oldest);
	if (t < 0)
		goto out;
	{
		/* the commits squashed named, as the target is */
		const char *target = ui.sv.ids[t];
		struct rewrite w = { "Squash",
				     &target,
				     1,
				     NULL,
				     false,
				     false,
				     (const char *const *)ids,
				     n };

		if (!ask_rewrite_w(&w))
			goto out;
	}
	if (squash_into_plan(ui.r, ui.sv.ids[t], ids, n, NULL, &p)) {
		msg_repo_err();
		goto out;
	}
	/* a choice after the yes, which goes on with either message */
	yes = ask_choice(SQUASH_CHOICE, "ekEK", SQUASH_CHOICE_KEYS,
			 SQUASH_CHOICE_SHORT);
	if (!yes) {
		set_msg(false, "not squashed");
		squash_plan_release(&p);
		goto out;
	}
	if (yes == 'e' || yes == 'E') {
		if (edit_message(&p, &msg)) {
			squash_plan_release(&p);
			goto out;
		}
		squash_into_set_message(ui.r, &p, msg.buf);
	}
	rc = squash_run(ui.r, &p);
	if (rc) {
		msg_repo_err();
	} else {
		squash_into_summary(&p, &done);
		set_msg(false, "%s", done.buf);
		smarks_clear();
	}
	show_warnings();
	squash_plan_release(&p);
	reload();
out:
	free(ids);
	sb_release(&msg);
	sb_release(&done);
}

void act_signoff_series(void)
{
	struct strbuf done = STRBUF_INIT;
	struct argv want = ARGV_INIT;
	size_t n = 0, oldest = 0;
	const char **ids;
	int rc;

	if (ui.split.active || ui.series.op != OP_NONE) {
		set_msg(true, OP_BUSY_MSG);
		return;
	}
	if (!ui.sv.own) {
		set_msg(true, "sign off works on the series of HEAD");
		return;
	}
	/* the commits chosen, never a guess at the whole series */
	sv_load_range();
	ids = chosen(&n, &oldest,
		     "on a commit of the series, or with commits marked (m): "
		     "{signoff-series} signs them off");
	if (!ids)
		return;
	/* the question names those that get it, not those that have it */
	if (commits_signoff_wanted(ui.r, ids, n, &want)) {
		msg_repo_err();
	} else if (!want.n) {
		set_msg(false,
			n == 1 ? "it is signed off" : "they are signed off");
	} else if (ask_rewrite_messages(REWRITE_SIGNOFF,
					(const char *const *)want.v, want.n)) {
		rc = commits_signoff(ui.r, (const char *const *)want.v, want.n,
				     &done);
		if (rc) {
			msg_repo_err();
		} else {
			set_msg(false, "%s", done.buf);
			smarks_clear();
		}
		reload();
	}
	argv_clear(&want);
	free(ids);
	sb_release(&done);
}
