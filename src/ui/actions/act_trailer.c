// SPDX-License-Identifier: MIT
/*
 * The trailer menu: a kind, then its value (a person of the history, a
 * commit, a link), added to what the Message pane shows: the message being
 * written, the commit shown, or in the Series pane the marked commits.
 */
#include "ui/actions/act_trailer.h"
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
#include <strings.h>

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

/* Whether s, any case, has every character of the filter f in it. */
static bool matches(const char *s, const char *f)
{
	size_t n = strlen(f);

	for (; *s; s++)
		if (!strncasecmp(s, f, n))
			return true;
	return !n;
}

/*
 * A person for kind: "Name <email>" typed, else chosen among the people
 * of the history that match what was typed. NULL when given up.
 */
static char *ask_person(const char *kind)
{
	struct argv people = ARGV_INIT, shown = ARGV_INIT, rows = ARGV_INIT;
	char q[160], buf[256] = "", title[200];
	struct strbuf row = STRBUF_INIT;
	char *res = NULL;
	bool you;
	size_t i;
	long k;

	snprintf(q, sizeof(q),
		 "%s: Name <email>, or part of a name (Enter: everyone): ",
		 kind);
	if (!prompt(q, buf, sizeof(buf)))
		return NULL;
	if (strchr(buf, '<') && strchr(buf, '@') && buf[strlen(buf) - 1] == '>')
		return xstrdup(buf);
	if (trailer_people(ui.r, TRAILER_PEOPLE_COMMITS, &people, &you)) {
		msg_repo_err();
		return NULL;
	}
	/* you first, marked on the screen only */
	for (i = 0; i < people.n; i++) {
		if (!matches(people.v[i], buf))
			continue;
		argv_push(&shown, people.v[i]);
		sb_reset(&row);
		sb_adds(&row, people.v[i]);
		if (you && !i)
			sb_adds(&row, "  (you)");
		argv_push(&rows, row.buf);
	}
	if (!shown.n) {
		set_msg(true,
			"no one in the history's trailers matches '%s': "
			"type Name <email>",
			buf);
	} else {
		snprintf(title, sizeof(title), "%s: who?", kind);
		k = pick_list(title, rows.v, rows.n, 0, NULL);
		if (k >= 0)
			res = xstrdup(shown.v[k]);
	}
	argv_clear(&people);
	argv_clear(&shown);
	argv_clear(&rows);
	sb_release(&row);
	return res;
}

/* A commit for Fixes: typed, else chosen from HEAD's history. */
static char *ask_fixes(const char *kind)
{
	char q[160], buf[256] = "";

	snprintf(q, sizeof(q),
		 "%s: a commit (Enter: choose from a list): ", kind);
	if (!prompt(q, buf, sizeof(buf)))
		return NULL;
	if (*buf)
		return xstrdup(buf);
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
 * The menu's lines: each kind, your Signed-off-by with your name, and the
 * tidy last.
 */
static char **menu_lines(void)
{
	char **lines = xcalloc(ntrailer_kinds + 1, sizeof(*lines));
	char *me = signoff_line(ui.r);
	size_t i;

	sb_reset(&ui.r->err);
	for (i = 0; i < ntrailer_kinds; i++)
		lines[i] = xstrdup(trailer_kinds[i].value == TV_SELF && me ?
					   me :
					   trailer_kinds[i].token);
	lines[ntrailer_kinds] = xstrdup(TIDY_ENTRY);
	free(me);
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
	    !confirm_list(lines.v[0], lines.v + 1, lines.n - 1, "tidy", NULL)) {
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

static void add(const struct argv *ids, const struct argv *lines)
{
	struct strbuf done = STRBUF_INIT;
	int rc;

	if (ids->n &&
	    !ask_rewrite_messages(REWRITE_TRAILER, (const char *const *)ids->v,
				  ids->n))
		return;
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
	value = k->value == TV_PERSON ? ask_person(k->token) :
		k->value == TV_COMMIT ? ask_fixes(k->token) :
		k->value == TV_TEXT   ? ask_text(k->token) :
					NULL;
	if (k->value != TV_SELF && !value)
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
