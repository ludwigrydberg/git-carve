// SPDX-License-Identifier: MIT
/*
 * The trailer menu: a kind, then its value (a person of the history, a
 * commit, a link), added to what the Message pane shows: the message being
 * written, the commit shown, or in the Series pane the marked commits.
 */
#include "ui/actions/act_trailer.h"
#include "ui/actions/confirm.h"
#include "ui/ui_int.h"
#include "ui/view/state.h"
#include "ui/view/sview.h"
#include "ui/base/msg.h"
#include "ui/actions/overlay.h"
#include "ui/actions/rewrite.h"
#include "ui/actions/act_edit.h"
#include "ops/trailer.h"
#include "ops/ask.h"
#include "ops/people.h"
#include "shared/message.h"
#include "shared/opstate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * The commits the trailer goes on into ids, none for the message being
 * written, and what to call them into what.
 */
static void targets(struct argv *ids, char *what, size_t sz)
{
	const char *c = ui.active == P_SERIES ? sv_commit(ui.sv.sel) :
						ui.ccommit;
	size_t i;

	if (ui.active == P_SERIES && ui.nsmarks) {
		for (i = 0; i < ui.nsmarks; i++)
			argv_push(ids, ui.smarks[i]);
		snprintf(what, sz, "the %zu marked commit%s", ui.nsmarks,
			 ui.nsmarks == 1 ? "" : "s");
	} else if (c) {
		argv_push(ids, c);
		snprintf(what, sz, "%.7s", c);
	} else {
		snprintf(what, sz, "the message being written");
	}
}

#define TYPE_ROW "Someone else: type Name <email>"

/*
 * A person for kind on the commits ids, chosen from a list: you first
 * (marked on the screen only), their authors, the people of the
 * history's trailers, and last a row to type someone else as Name
 * <email>, which comes at once with nobody to list. NULL when given up.
 */
static char *ask_person(const char *kind, const struct argv *ids)
{
	struct argv people = ARGV_INIT, rows = ARGV_INIT;
	char q[160], buf[256] = "", title[200];
	struct strbuf row = STRBUF_INIT;
	char *res = NULL;
	bool you;
	size_t i;
	long k;

	if (trailer_people(ui.r, TRAILER_PEOPLE_COMMITS, ids->v, ids->n,
			   &people, &you)) {
		msg_repo_err();
		return NULL;
	}
	for (i = 0; i < people.n; i++) {
		sb_reset(&row);
		sb_adds(&row, people.v[i]);
		if (you && !i)
			sb_adds(&row, "  (you)");
		argv_push(&rows, row.buf);
	}
	argv_push(&rows, TYPE_ROW);
	snprintf(title, sizeof(title), "%s: who?", kind);
	k = people.n ? pick_filtered(title, rows.v, rows.n, true) : 0;
	if (k >= 0 && (size_t)k < people.n) {
		res = xstrdup(people.v[k]);
	} else if (k >= 0) {
		snprintf(q, sizeof(q), "%s: Name <email>: ", kind);
		if (prompt(q, buf, sizeof(buf)) && trailer_person_ok(buf))
			res = xstrdup(buf);
		else if (*buf)
			set_msg(true, TRAILER_NOT_PERSON, kind, buf);
	}
	argv_clear(&people);
	argv_clear(&rows);
	sb_release(&row);
	return res;
}

/*
 * A commit for Fixes: typed, else chosen from HEAD's history. Without
 * commits there is no list to offer, and only typing.
 */
static char *ask_fixes(const char *kind)
{
	char q[160], buf[256] = "";

	snprintf(q, sizeof(q), "%s: a commit%s: ", kind,
		 ui.head_oid ? " (Enter: choose from a list)" : "");
	if (!prompt(q, buf, sizeof(buf)))
		return NULL;
	if (*buf || !ui.head_oid)
		return *buf ? xstrdup(buf) : NULL;
	snprintf(q, sizeof(q), "%s: which commit?", kind);
	return pick_commit_sel(q, "HEAD", NULL, false);
}

static char *ask_text(const char *kind)
{
	char q[160], buf[1024] = "";

	snprintf(q, sizeof(q), "%s: ", kind);
	return prompt(q, buf, sizeof(buf)) && *buf ? xstrdup(buf) : NULL;
}

#define TIDY_ENTRY "Tidy the trailers: in order, once each"

/*
 * The menu's lines: each kind and the tidy last.
 */
static char **menu_lines(void)
{
	char **lines = xcalloc(ntrailer_kinds + 1, sizeof(*lines));
	size_t i;

	for (i = 0; i < ntrailer_kinds; i++)
		lines[i] = xstrdup(trailer_kinds[i].token);
	lines[ntrailer_kinds] = xstrdup(TIDY_ENTRY);
	return lines;
}

static void lines_push(struct argv *a, const char *p, size_t n)
{
	char *l = xstrndup(p, n);

	argv_push(a, l);
	free(l);
}

/* The trailers of ids tidied after showing their new blocks, else the draft's. */
static void tidy(const struct argv *ids)
{
	struct strbuf pv = STRBUF_INIT, done = STRBUF_INIT, q = STRBUF_INIT;
	const char *const *v = (const char *const *)ids->v;
	struct argv lines = ARGV_INIT;
	const char *p;
	size_t n;
	int rc;

	if (!ids->n) {
		rc = draft_tidy(ui.r, &done);
		goto out;
	}
	rc = commits_tidy(ui.r, v, ids->n, &pv, &done);
	if (rc || !pv.len)
		goto out;
	ask_tidy(&pv, &q);
	for (p = sb_str(&q); *p; p += n + (p[n] != 0)) {
		n = strcspn(p, "\n");
		lines_push(&lines, p, n);
	}
	sb_reset(&done);
	/* the question is the title, the blocks the lines */
	if (!lines.n || !lines.v ||
	    !confirm_list(lines.v[0], lines.v + 1, lines.n - 1, NULL)) {
		sb_adds(&done, "not tidied");
		goto out;
	}
	rc = commits_tidy(ui.r, v, ids->n, NULL, &done);
out:
	if (rc)
		msg_repo_err();
	else
		set_msg(false, "%s", done.buf);
	if (!rc && ids->n && ui.nsmarks)
		smarks_clear();
	if (ids->n)
		reload();
	else
		load_draft();
	argv_clear(&lines);
	sb_release(&pv);
	sb_release(&done);
	sb_release(&q);
}

/*
 * The question before lines go on commits names those whose message
 * changes: 1 asked yes (or none to ask about, *want empty), 0 no, -1 an
 * error with the message.
 */
static int ask_add(const struct argv *ids, const struct argv *lines,
		   struct argv *want)
{
	if (commits_lines_wanted(ui.r, (const char *const *)ids->v, ids->n,
				 lines, want)) {
		msg_repo_err();
		return -1;
	}
	return !want->n ||
	       ask_rewrite_messages(REWRITE_TRAILER,
				    (const char *const *)want->v, want->n);
}

static void add(const struct argv *ids, const struct argv *lines)
{
	struct strbuf done = STRBUF_INIT;
	struct argv want = ARGV_INIT;
	int rc;

	if (ids->n && ask_add(ids, lines, &want) != 1) {
		argv_clear(&want);
		return;
	}
	/* none that changes: commits_add_lines says they have it */
	if (ids->n && want.n)
		ids = &want;
	rc = ids->n ? commits_add_lines(ui.r, (const char *const *)ids->v,
					ids->n, lines, &done) :
		      draft_add_lines(ui.r, lines, &done);

	if (rc) {
		msg_repo_err();
	} else {
		set_msg(false, "%s", done.buf);
		if (ids->n && ui.nsmarks)
			smarks_clear();
	}
	sb_release(&done);
	if (ids->n)
		reload();
	else
		load_draft();
	argv_clear(&want);
}

void act_trailers(void)
{
	struct argv ids = ARGV_INIT, lines = ARGV_INIT;
	const struct trailer_kind *k;
	char **menu, *value = NULL;
	char what[64], title[128];
	long pick;
	size_t i;

	if (ui.split.active || ui.series.op != OP_NONE) {
		set_msg(true, OP_BUSY_MSG);
		return;
	}
	targets(&ids, what, sizeof(what));
	snprintf(title, sizeof(title), "Add a trailer to %s", what);
	menu = menu_lines();
	pick = pick_list(title, menu, ntrailer_kinds + 1, 0, NULL);
	for (i = 0; i <= ntrailer_kinds; i++)
		free(menu[i]);
	free(menu);
	if (pick == (long)ntrailer_kinds)
		tidy(&ids);
	if (pick < 0 || pick == (long)ntrailer_kinds)
		goto out;
	k = &trailer_kinds[pick];
	value = k->value == TV_PERSON ? ask_person(k->token, &ids) :
		k->value == TV_COMMIT ? ask_fixes(k->token) :
					ask_text(k->token);
	if (!value)
		goto out;
	if (trailer_lines(ui.r, k->token, value, &lines))
		msg_repo_err();
	else
		add(&ids, &lines);
out:
	free(value);
	argv_clear(&ids);
	argv_clear(&lines);
}

bool t_takes_side(void)
{
	return ui.active != P_SERIES && ui.path && ui.fcur < ui.nitems &&
	       ui.fs[ui.items[ui.fcur].fi].unmerged;
}

void act_theirs_or_trailers(void)
{
	if (t_takes_side())
		act_resolve(true);
	else
		act_trailers();
}
