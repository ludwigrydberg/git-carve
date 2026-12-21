// SPDX-License-Identifier: MIT
#include "ops/ask.h"
#include "base/catfile.h"
#include "base/revs.h"
#include "ops/split.h"
#include "read/status.h"
#include "shared/publish.h"
#include "shared/rebase.h"
#include "shared/treecheck.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *ask_commit(struct repo *r, const char *rev, int abbrev, bool quote)
{
	struct strbuf spec = STRBUF_INIT, l = STRBUF_INIT;
	char *oid, *sub = NULL;

	if (!abbrev)
		return repo_commit_oneline(r, rev, quote);
	sb_addf(&spec, "%s^{commit}", rev);
	oid = repo_rev(r, spec.buf);
	if (oid)
		sub = repo_commit_subject(r, oid);
	if (sub)
		sb_addf(&l, quote ? "%.*s \"%s\"" : "%.*s %s", abbrev, oid,
			sub);
	free(oid);
	free(sub);
	sb_release(&spec);
	if (!l.len) {
		sb_release(&l);
		return NULL;
	}
	return sb_detach(&l);
}

void ask_split(struct repo *r, const char *older, int abbrev, struct strbuf *q)
{
	char *line = ask_commit(r, older ? older : "HEAD", abbrev, true);

	if (older)
		sb_addf(q,
			"Split %s (the commits above it are replayed when it "
			"is finished)?",
			line ? line : older);
	else
		sb_addf(q, "Split HEAD %s?", line ? line : "(none)");
	free(line);
}

void ask_split_abort(struct repo *r, struct strbuf *q)
{
	struct split_state st;

	split_state_load(r, &st);
	sb_addf(q, "Abort the split and restore %.7s?", st.orig ? st.orig : "");
	split_state_release(&st);
}

void ask_split_abort_force(const char *why, struct strbuf *q)
{
	sb_addf(q, "%s \xe2\x80\x94 %s?", why,
		strstr(why, "forgets") ? "forget it" : "discard them");
}

void ask_split_fixup(struct repo *r, int abbrev, struct strbuf *q)
{
	char *line = ask_commit(r, "HEAD", abbrev, false);

	sb_addf(q, "Move it into %.200s, the commit below the split?",
		line ? line : "HEAD");
	free(line);
}

bool ask_bulk(size_t n, bool unstage, bool filtered, struct strbuf *q)
{
	if (n <= BULK_ASK)
		return false;
	sb_addf(q, "%s %zu files%s?", unstage ? "Unstage" : "Stage", n,
		filtered ? " that match the filter" : "");
	return true;
}

void ask_discard_lines(size_t n, struct strbuf *q)
{
	sb_addf(q, "Discard %zu changed line%s from the work tree?" ASK_UNDOES,
		n, n == 1 ? "" : "s");
}

void ask_discard_file(const char *path, const char *from, bool untracked,
		      struct strbuf *q)
{
	if (from)
		sb_addf(q,
			"Discard the rename %.200s -> %.200s? The new file is "
			"deleted, the old one back" ASK_UNDOES,
			from, path);
	else
		sb_addf(q,
			"Discard all unstaged changes of %.200s%s?" ASK_UNDOES,
			path,
			untracked ? " (an untracked file: it is deleted)" : "");
}

void ask_remove(const char *path, struct strbuf *q)
{
	sb_addf(q, "Delete %.200s and stage its deletion?" ASK_UNDOES, path);
}

void ask_ignore(const char *path, struct strbuf *q)
{
	struct strbuf pat = STRBUF_INIT;

	exclude_pattern(path, &pat);
	sb_addf(q, "Add %.200s to .git/info/exclude?", pat.buf);
	sb_release(&pat);
}

void ask_take_side(bool theirs, const char *path, struct strbuf *q)
{
	sb_addf(q,
		"Take %s for all of %.200s? Resolutions already made in it "
		"are lost",
		theirs ? "theirs" : "ours", path);
}

void ask_drop(bool one, struct strbuf *q)
{
	sb_adds(q, one ? "Drop the line from the commit (and the work "
			 "tree)?" ASK_UNDOES :
			 "Drop the selected lines (or the file) from the "
			 "commit and the work tree?" ASK_UNDOES);
}

bool ask_keep(struct repo *r, struct strbuf *q)
{
	char *k = keep_question(r);

	if (!k)
		return false;
	sb_adds(q, k);
	free(k);
	return true;
}

void ask_undo_force(const char *why, struct strbuf *q)
{
	/* without the hint of the CLI */
	const char *hint = strstr(why, " (use --force");

	sb_addf(q, "%.*s. Undo anyway?",
		(int)(hint && hint - why < 150 ? hint - why : 150), why);
}

void ask_squash(struct repo *r, const struct squash_plan *p, struct strbuf *q)
{
	char *subj = repo_commit_subject(r, p->c[p->first].id);

	sb_addf(q,
		"Squash %d fixup%s into %d commit%s, from %.7s \"%.80s\" up%s?",
		p->nfix, p->nfix == 1 ? "" : "s", p->ntargets,
		p->ntargets == 1 ? "" : "s", p->c[p->first].id,
		subj ? subj : "",
		p->left.len ?
			" (some have no commit in the series: they stay)" :
			"");
	free(subj);
}

void ask_tidy(const struct strbuf *preview, struct strbuf *q)
{
	const char *p = sb_str(preview);
	int n = 0;

	for (; *p; p += strcspn(p, "\n") + (p[strcspn(p, "\n")] != 0))
		n += *p != ' ';
	sb_addf(q, "Tidy the trailers of %d commit%s as below?\n%s", n,
		n == 1 ? "" : "s", sb_str(preview));
	sb_rtrim(q);
}

void move_scope(struct strbuf *out, bool staged, size_t lines, size_t whole,
		const char *path, size_t nfiles)
{
	if (staged) {
		sb_adds(out, "what is staged");
		return;
	}
	if (lines && !whole)
		sb_addf(out, "%zu line%s of ", lines, lines == 1 ? "" : "s");
	else if (whole && !lines)
		sb_adds(out, "all changes of ");
	else
		sb_adds(out, "the changes of ");
	if (nfiles == 1 && path)
		sb_adds(out, path);
	else
		sb_addf(out, "%zu files", nfiles);
}

size_t sel_lines(const char *spec)
{
	const char *p = spec;
	size_t n = 0;

	if (!p)
		return 0;
	while (*p) {
		long a, b;

		p += strspn(p, " ,");
		if (!strncmp(p, "new:", 4) || !strncmp(p, "old:", 4))
			p += 4;
		else if (*p == 'n' || *p == 'o')
			p++;
		if (parse_long(p, &p, &a))
			break;
		b = a;
		if (*p == '-' && parse_long(p + 1, &p, &b))
			break;
		n += b >= a ? (size_t)(b - a) + 1 : 1;
	}
	return n;
}

void ask_rewrite_row(const char *line, bool chosen, struct strbuf *out)
{
	const char *subj = strchr(line, ' ');

	sb_addf(out, "%c %.7s %s%s", chosen ? '*' : ' ', line,
		subj ? subj + 1 : "", chosen ? "" : "  (only a new id)");
}

/* Whether another of the n subjects is subjs[i]. */
static bool subject_twice(const char *const *subjs, size_t n, size_t i)
{
	size_t j;

	for (j = 0; j < n; j++)
		if (j != i && !strcmp(subjs[j], subjs[i]))
			return true;
	return false;
}

void ask_rewrite_text(const char *what, const char *const *ids,
		      const char *const *subjs, size_t n, long count,
		      struct strbuf *q)
{
	size_t i, known = 0;

	for (i = 0; subjs && n <= REWRITE_NAMED && i < n; i++)
		known += subjs[i] != NULL;
	if (n == 1 && known) {
		sb_addf(q, "%s %.7s \"%s\"? ", what, ids[0], subjs[0]);
	} else if (n == 1) {
		sb_addf(q, "%s %.7s? ", what, ids[0]);
	} else if (known == n) {
		sb_addf(q, "%s %zu commits (", what, n);
		for (i = 0; i < n; i++) {
			sb_addf(q, "%s\"%s\"", i ? ", " : "", subjs[i]);
			/* the same subject twice: told apart by id */
			if (subject_twice(subjs, n, i))
				sb_addf(q, " %.7s", ids[i]);
		}
		sb_adds(q, ")? ");
	} else {
		sb_addf(q, "%s %zu commits? ", what, n);
	}
	if (count == 1)
		sb_adds(q, "1 commit gets a new id");
	else if (count > 0)
		sb_addf(q, "%ld commits get new ids", count);
	else
		sb_adds(q, "It and the commits above get new ids");
}

void ask_squash_what(const char *const *ids, const char *const *subjs, size_t n,
		     struct strbuf *what)
{
	if (n == 1 && subjs[0])
		sb_addf(what, "Squash %.7s \"%s\" into", ids[0], subjs[0]);
	else if (n == 1)
		sb_addf(what, "Squash %.7s into", ids[0]);
	else
		sb_addf(what, "Squash %zu commits into", n);
}

void ask_squash_rows(const char *const *ids, const char *const *subjs, size_t n,
		     struct strbuf *q)
{
	size_t i;

	if (n < 2)
		return;
	sb_addf(q, "\nThe %zu commits squashed:", n);
	for (i = 0; i < n; i++)
		sb_addf(q, "\n  %.7s %s", ids[i], subjs[i] ? subjs[i] : "");
}

/* Whether id is a commit id, which the log can show. */
static bool is_oid(const char *id)
{
	size_t len = strlen(id);

	return len >= 7 && strspn(id, "0123456789abcdef") == len;
}

/* The index of commit id among the lines "<oid> <subject>" of l, or -1. */
static long line_of(struct repo *r, const struct argv *l, const char *id)
{
	char *oid = is_oid(id) ? NULL : repo_rev(r, id);
	const char *c = oid ? oid : id;
	long k = -1;
	size_t i;

	for (i = 0; k < 0 && i < l->n; i++)
		if (!strncmp(l->v[i], c, strlen(c)))
			k = (long)i;
	free(oid);
	return k;
}

/*
 * How many commits w gives new ids among nl lines, with at the line of
 * each of its commits and of also. 0 if unknown, -1 if one is past the
 * series (published: the rewrite says so).
 */
static long rewritten(const struct rewrite *w, const long *at, size_t nl)
{
	long count = 0, k;
	size_t i;

	for (i = 0; i < w->n + (w->also ? 1 : 0); i++) {
		k = at[i];
		if (k < 0)
			return nl < SERIES_MAX ? -1 : 0;
		/* a new commit after also leaves also as it is */
		k += i < w->n || !w->kept ? 1 : 0;
		if (k > count)
			count = k;
	}
	return count;
}

bool ask_rewrite_head(struct repo *r, const char *what, struct strbuf *q)
{
	char *name = publish_rewritable_at(r, "HEAD");
	bool ask = name != NULL;

	if (ask)
		sb_addf(q, "%s HEAD? %s has it and needs a force push after",
			what, name);
	free(name);
	return ask;
}

bool ask_rewrite_commits(struct repo *r, const struct rewrite *w,
			 struct strbuf *q)
{
	struct strbuf out = STRBUF_INIT, one = STRBUF_INIT;
	const char *subjs[REWRITE_NAMED] = { NULL };
	const char *ids[REWRITE_NAMED] = { NULL };
	struct argv a = ARGV_INIT, l = ARGV_INIT;
	const char *p, *line;
	bool ask = false;
	long *at = NULL;
	long count, k;
	size_t len, i;
	char num[16];

	snprintf(num, sizeof(num), "-n%d", SERIES_MAX);
	argv_pushl(&a, "log", "--first-parent", num, "--format=%H %s", "HEAD",
		   "--not", NULL);
	publish_args(r, &a);
	if (git_argv(r, &a, &out, NULL))
		goto out;
	p = sb_str(&out);
	while ((line = next_line(&p, sb_str(&out) + out.len, &len))) {
		sb_reset(&one);
		sb_add(&one, line, len);
		argv_push(&l, one.buf);
	}
	/* the line of each commit, one look each */
	at = xcalloc(w->n + 1, sizeof(*at));
	for (i = 0; i < w->n + (w->also ? 1 : 0); i++)
		at[i] = line_of(r, &l, i < w->n ? w->ids[i] : w->also);
	count = rewritten(w, at, l.n);
	/* HEAD alone as amend, asked only on a branch for CI */
	if (count == 1 && !w->head_asks)
		ask = ask_rewrite_head(r, w->what, q);
	/* or past the series */
	if (count < 0 || (count == 1 && !w->head_asks))
		goto out;
	/* the subjects of the few named, after the id of each line */
	ids[0] = w->ids[0];
	for (i = 0; w->n <= REWRITE_NAMED && i < w->n; i++) {
		k = at[i] >= 0 && (size_t)at[i] < l.n ? at[i] : -1;
		line = k >= 0 ? strchr(l.v[k], ' ') : NULL;
		subjs[i] = line ? line + 1 : NULL;
		ids[i] = k >= 0 ? l.v[k] : w->ids[i];
	}
	if (w->nfrom) {
		/* a squash: the commits squashed by their subjects, from l */
		const char **fs = xcalloc(w->nfrom, sizeof(*fs));
		struct strbuf what = STRBUF_INIT;

		for (i = 0; i < w->nfrom; i++) {
			k = line_of(r, &l, w->from[i]);
			if (k < 0 || (size_t)k >= l.n)
				continue;
			line = strchr(l.v[k], ' ');
			fs[i] = line ? line + 1 : NULL;
		}
		ask_squash_what(w->from, fs, w->nfrom, &what);
		ask_rewrite_text(what.buf, ids, subjs, w->n, count, q);
		ask_squash_rows(w->from, fs, w->nfrom, q);
		sb_release(&what);
		free(fs);
	} else {
		ask_rewrite_text(w->what, ids, subjs, w->n, count, q);
	}
	/* more than it names: every commit that gets a new id below it */
	for (k = 0; w->n > REWRITE_NAMED && k < count && (size_t)k < l.n; k++) {
		bool chosen = false;

		for (i = 0; i < w->n && !chosen; i++)
			chosen = at[i] == k;
		sb_addch(q, '\n');
		ask_rewrite_row(l.v[k], chosen, q);
	}
	ask = true;
out:
	free(at);
	argv_clear(&a);
	argv_clear(&l);
	sb_release(&out);
	sb_release(&one);
	return ask;
}
