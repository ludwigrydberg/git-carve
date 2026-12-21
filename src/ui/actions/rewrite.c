// SPDX-License-Identifier: MIT
/* The question before a rewrite of commits, with what it rewrites. */
#include "ui/actions/rewrite.h"
#include "ui/actions/confirm.h"
#include "base/carvelock.h"
#include "base/catfile.h"
#include "ui/ui_int.h"
#include "ui/view/sview.h"
#include "ui/base/msg.h"
#include "ui/base/term.h"
#include "ui/base/text.h"
#include "ui/actions/overlay.h"

#include <stdio.h>
#include <string.h>

/* The index of id among the commits of the pane, newest first, or -1. */
static long commit_index(const char *id)
{
	size_t row = sv_row_of(id);

	if (row == (size_t)-1)
		return -1;
	return (long)(row - (ui.sv.own ? 1 : 0));
}

/*
 * The answer to q, asked about the series on the screen: 1 yes, 0 no,
 * -1 a yes refused with the message, as HEAD, its branch or the index
 * changed while q was open (guard.h). With rows, q heads a list of them
 * that can be scrolled.
 */
static int ask_for_head(struct strbuf *q, const struct argv *rows)
{
	bool yes = rows ? confirm_list(q->buf, rows->v, rows->n, NULL) :
			  ask_yes(q);

	return yes ? 1 : ui.guard.refused ? -1 : 0;
}

bool ask_amend(const char *what)
{
	struct strbuf q = STRBUF_INIT;
	int yes;

	if (!ask_rewrite_head(ui.r, what, &q)) {
		sb_release(&q);
		return true;
	}
	yes = ask_for_head(&q, NULL);
	sb_release(&q);
	switch (yes) {
	case 1:
		return true;
	case 0:
		set_msg(false, "nothing rewritten");
		break;
	default:
		break;
	}
	return false;
}

bool ask_rewrite(const char *what, const char *const *ids, size_t n)
{
	struct rewrite w = { what, ids, n, NULL, false, false, NULL, 0 };

	return ask_rewrite_w(&w);
}

bool ask_rewrite_messages(const char *what, const char *const *ids, size_t n)
{
	struct rewrite w = { what, ids, n, NULL, false, true, NULL, 0 };

	return ask_rewrite_w(&w);
}

/*
 * How many commits w gives new ids, 0 if one is not loaded, -1 (with
 * the message) if one is published.
 */
static long sv_rewritten(const struct rewrite *w)
{
	long count = 0, k;
	const char *id;
	size_t i;

	for (i = 0; i < w->n + (w->also ? 1 : 0); i++) {
		id = i < w->n ? w->ids[i] : w->also;
		k = commit_index(id);
		/* below the divider: published */
		if (k >= 0 && ui.sv.bounded && (size_t)k >= ui.sv.inrange) {
			set_msg(true, PUBLISHED_ROW, id,
				ui.sv.base_name ? ui.sv.base_name :
						  "below the series");
			return -1;
		}
		if (k < 0)
			return 0;
		/* a new commit after also leaves also as it is */
		k += i < w->n || !w->kept ? 1 : 0;
		if (k > count)
			count = k;
	}
	return count;
}

/*
 * The commits that get new ids, newest first, those w chose marked, in
 * rows: for a question that cannot name them all.
 */
static void rewrite_rows(const struct rewrite *w, long count, struct argv *rows)
{
	struct strbuf row = STRBUF_INIT;
	bool chosen;
	size_t i;
	long k;

	for (k = 0; k < count && (size_t)k < ui.sv.n; k++) {
		for (chosen = false, i = 0; i < w->n && !chosen; i++)
			chosen = commit_index(w->ids[i]) == k;
		sb_reset(&row);
		ask_rewrite_row(ui.sv.lines[k], chosen, &row);
		argv_push(rows, row.buf);
	}
	sb_release(&row);
}

/* The lines of q after its first into rows, q its first alone. */
static void split_rows(struct strbuf *q, struct argv *rows)
{
	struct strbuf row = STRBUF_INIT;
	char *nl = strchr(q->buf, '\n');
	const char *p;
	size_t len;

	if (!nl)
		return;
	for (p = nl + 1; *p;) {
		len = strcspn(p, "\n");
		sb_reset(&row);
		sb_add(&row, p, len);
		argv_push(rows, row.buf);
		p += len + (p[len] ? 1 : 0);
	}
	sb_release(&row);
	q->len = (size_t)(nl - q->buf);
	*nl = '\0';
}

/* The subject of id from the line of the pane, or NULL. */
static const char *subject_of(const char *id)
{
	long k = commit_index(id);
	const char *s = k >= 0 ? strchr(ui.sv.lines[k], ' ') : NULL;

	return s ? s + 1 : NULL;
}

/* ask_rewrite_text for w, a squash with the commits it squashes. */
static void ask_with_from(const struct rewrite *w, const char *const *subjs,
			  long count, struct strbuf *q)
{
	struct strbuf what = STRBUF_INIT;
	const char **fs;
	size_t i;

	if (!w->nfrom) {
		ask_rewrite_text(w->what, w->ids, subjs, w->n, count, q);
		return;
	}
	fs = xcalloc(w->nfrom, sizeof(*fs));
	for (i = 0; i < w->nfrom; i++)
		fs[i] = subject_of(w->from[i]);
	ask_squash_what(w->from, fs, w->nfrom, &what);
	ask_rewrite_text(what.buf, w->ids, subjs, w->n, count, q);
	ask_squash_rows(w->from, fs, w->nfrom, q);
	sb_release(&what);
	free(fs);
}

bool ask_rewrite_w(const struct rewrite *w)
{
	const char *subjs[REWRITE_NAMED] = { NULL };
	long count = sv_rewritten(w), k;
	struct strbuf q = STRBUF_INIT;
	struct argv rows = ARGV_INIT;
	size_t i;
	int yes;

	if (count < 0)
		return false;
	/* HEAD alone, as amend, asks only on a branch for CI */
	if (count == 1 && !w->head_asks)
		return ask_amend(w->what);
	/* not loaded in the pane: git says its subject and the count */
	if (count || !ask_rewrite_commits(ui.r, w, &q)) {
		sb_reset(&q);
		for (i = 0; w->n <= REWRITE_NAMED && i < w->n; i++) {
			k = commit_index(w->ids[i]);
			subjs[i] = k >= 0 ? strchr(ui.sv.lines[k], ' ') : NULL;
			subjs[i] = subjs[i] ? subjs[i] + 1 : NULL;
		}
		ask_with_from(w, subjs, count, &q);
	}
	if (strchr(q.buf, '\n')) {
		/* git's rows of the commits, under the question */
		split_rows(&q, &rows);
	}
	/* too many to name: the count, over a list of the commits */
	if (!rows.n && w->n > REWRITE_NAMED) {
		sb_reset(&q);
		ask_rewrite_text(w->what, w->ids, NULL, w->n, count, &q);
		if (count > 0)
			rewrite_rows(w, count, &rows);
	}
	yes = ask_for_head(&q, rows.n ? &rows : NULL);
	argv_clear(&rows);
	sb_release(&q);
	if (!yes)
		set_msg(false, "nothing rewritten");
	return yes == 1;
}
