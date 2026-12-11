// SPDX-License-Identifier: MIT
/*
 * Trailers on the message being written and on commits. Commits whose
 * messages change and nothing else are made again on their own trees with
 * one git fast-import (treeseq.h) and no merge: one git lists the commits,
 * the cat-file in use reads them, one writes them and one moves the
 * branch, whatever their number.
 */
#include "ops/trailer.h"
#include "base/catfile.h"
#include "base/spawn.h"
#include "base/config.h"
#include "shared/message.h"
#include "shared/opstate.h"
#include "shared/rebase.h"
#include "shared/rewrite.h"
#include "shared/trailers.h"
#include "shared/treeseq.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CODEV "Co-developed-by"
#define SOB "Signed-off-by"

const struct trailer_kind trailer_kinds[] = {
	{ SOB, TV_SELF },
	{ "Reviewed-by", TV_PERSON },
	{ "Tested-by", TV_PERSON },
	{ "Acked-by", TV_PERSON },
	{ "Reported-by", TV_PERSON },
	{ "Suggested-by", TV_PERSON },
	{ CODEV, TV_PERSON },
	{ "Fixes", TV_COMMIT },
	{ "Link", TV_TEXT },
	{ "Closes", TV_TEXT },
};
const size_t ntrailer_kinds = sizeof(trailer_kinds) / sizeof(*trailer_kinds);

static const struct trailer_kind *kind_of(const char *token)
{
	size_t i;

	for (i = 0; token && i < ntrailer_kinds; i++)
		if (!strcasecmp(trailer_kinds[i].token, token))
			return &trailer_kinds[i];
	return NULL;
}

/* "Fixes: <12 hex> ("subject")" of the commit rev. */
static int fixes_line(struct repo *r, const char *rev, struct strbuf *sb)
{
	char *id = repo_rev(r, rev);
	struct cmeta c;
	size_t n;

	if (!id)
		return repo_err(r, "no commit '%s'", rev);
	if (cmeta_read(r, id, &c)) {
		free(id);
		return -1;
	}
	n = strcspn(c.msg, "\n");
	sb_addf(sb, "Fixes: %.12s (\"%.*s\")", id, (int)n, c.msg);
	cmeta_release(&c);
	free(id);
	return 0;
}

int trailer_lines(struct repo *r, const char *token, const char *value,
		  struct argv *lines)
{
	const struct trailer_kind *k = kind_of(token);
	struct strbuf sb = STRBUF_INIT;
	char *me;

	if (!k)
		return repo_err(r, "no trailer '%s' in the menu",
				token ? token : "");
	if (k->value == TV_SELF) {
		me = signoff_line(r);
		if (!me)
			return -1;
		argv_push(lines, me);
		free(me);
		return 0;
	}
	while (value && (*value == ' ' || *value == '\t'))
		value++;
	if (!value || !*value || strchr(value, '\n'))
		return repo_err(r, "%s needs a value on one line", k->token);
	if (k->value == TV_COMMIT) {
		if (fixes_line(r, value, &sb))
			return -1;
	} else {
		sb_addf(&sb, "%s: %s", k->token, value);
	}
	argv_push(lines, sb_str(&sb));
	/* the person's Signed-off-by right after it, as the kernel wants */
	if (!strcmp(k->token, CODEV)) {
		sb_reset(&sb);
		sb_addf(&sb, SOB ": %s", value);
		argv_push(lines, sb_str(&sb));
	}
	sb_release(&sb);
	return 0;
}

bool message_add_lines(const char *msg, size_t len, const struct argv *lines,
		       struct strbuf *out)
{
	struct strbuf cur = STRBUF_INIT;
	bool changed = false;
	size_t i;

	sb_add(&cur, msg, len);
	for (i = 0; i < lines->n; i++) {
		bool pair = i + 1 < lines->n &&
			    !strncmp(lines->v[i], CODEV ":", strlen(CODEV) + 1);

		changed |=
			pair ? trailers_add_pair(cur.buf, cur.len, lines->v[i],
						 lines->v[i + 1], out) :
			       trailers_add(cur.buf, cur.len, lines->v[i], out);
		sb_reset(&cur);
		sb_add(&cur, out->buf, out->len);
		i += pair;
	}
	sb_reset(out);
	sb_add(out, cur.buf, cur.len);
	sb_release(&cur);
	return changed;
}

int draft_add_lines(struct repo *r, const struct argv *lines,
		    struct strbuf *msg)
{
	struct strbuf d = STRBUF_INIT, out = STRBUF_INIT;
	int rc = draft_read(r, &d);

	if (!rc && message_add_lines(d.buf, d.len, lines, &out))
		rc = draft_write(r, out.buf, out.len);
	else if (!rc)
		sb_adds(msg, "the message has it already");
	if (!rc && !msg->len)
		sb_addf(msg, "added %s", lines->v[0]);
	sb_release(&d);
	sb_release(&out);
	return rc;
}

/*
 * The first-parent commits of rev..HEAD, or of HEAD with a NULL rev,
 * oldest first, into ids. A merge among them is refused.
 */
static int chain(struct repo *r, struct argv *a, struct argv *ids)
{
	struct strbuf out = STRBUF_INIT;
	const char *pos, *end, *l;
	size_t len;
	int rc = 0;

	argv_push(a, "--");
	if (run_git(a, NULL, &out, NULL))
		rc = repo_err(r, SERIES_LIST_ERR);
	pos = sb_str(&out);
	end = pos + out.len;
	while (!rc && (l = next_line(&pos, end, &len))) {
		char *line = xstrndup(l, len), *sp = strchr(line, ' ');

		/* a merge has two parents */
		if (sp && strchr(sp + 1, ' '))
			rc = repo_err(r,
				      "%.7s is a merge: change the messages "
				      "with git rebase",
				      line);
		if (sp)
			*sp = '\0';
		argv_push(ids, line);
		free(line);
	}
	sb_release(&out);
	return rc;
}

static void chain_args(struct argv *a)
{
	argv_pushl(a, "rev-list", "--first-parent", "--parents", "--reverse",
		   NULL);
}

/*
 * The commits of base..HEAD, or else of the series as the Series pane has
 * it (series_revs), oldest first.
 */
static int series_ids(struct repo *r, const char *base, struct argv *ids)
{
	struct strbuf range = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	int rc = 0;

	chain_args(&a);
	if (base) {
		sb_addf(&range, "%s..HEAD", base);
		argv_push(&a, range.buf);
	} else if (series_revs(r, &a, NULL)) {
		/* not the whole history, which may be others' */
		rc = repo_err(r, "no upstream and no remote-tracking branch: "
				 "give the commit the series starts after");
	}
	if (!rc)
		rc = chain(r, &a, ids);
	argv_clear(&a);
	sb_release(&range);
	return rc;
}

/*
 * The commits from the oldest of want on to HEAD into ids, oldest first:
 * git merge-base finds the oldest of several, as all of them are on one
 * first-parent line.
 */
static int want_ids(struct repo *r, const struct argv *want, struct argv *ids)
{
	struct strbuf out = STRBUF_INIT, not = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	size_t i;
	int rc;

	if (!want->n || !want->v)
		return repo_err(r, "no commits");
	if (want->n > 1) {
		argv_pushl(&a, "merge-base", "--octopus", NULL);
		for (i = 0; i < want->n; i++)
			argv_push(&a, want->v[i]);
		rc = git_argv(r, &a, &out, NULL);
		argv_clear(&a);
		sb_rtrim(&out);
		if (rc || !out.len)
			return repo_err(r, "the commits are not on one line "
					   "of HEAD's first parents");
	} else {
		sb_adds(&out, want->v[0]);
	}
	chain_args(&a);
	argv_push(&a, "HEAD");
	sb_addf(&not, "^%s^@", out.buf);
	argv_push(&a, not.buf);
	rc = chain(r, &a, ids);
	argv_clear(&a);
	sb_release(&out);
	sb_release(&not);
	return rc;
}

/* Whether id is one of ids (full ids). */
static bool in_ids(const char *id, const struct argv *ids)
{
	size_t i;

	for (i = 0; i < ids->n; i++)
		if (!strcmp(id, ids->v[i]))
			return true;
	return false;
}

/* A rewrite: its steps, the new messages they point to, where it starts. */
struct rw_plan {
	struct tseq_step *s;
	size_t ns;
	struct argv msgs;
	long first; /* the first commit of ids that changes, or -1 */
};

/*
 * The rewrite of the commits of ids that want takes (all for a NULL want)
 * into p. Returns how many change, -1 on errors.
 */
static long plan(struct repo *r, const struct argv *ids,
		 const struct argv *want, const struct argv *lines,
		 struct rw_plan *p)
{
	struct strbuf m = STRBUF_INIT;
	long got = 0;
	size_t i;

	p->s = xcalloc(2 * ids->n + 1, sizeof(*p->s));
	p->first = -1;
	for (i = 0; i < ids->n; i++) {
		struct cmeta c;

		if (want && !in_ids(ids->v[i], want)) {
			argv_push(&p->msgs, "");
			continue;
		}
		if (cmeta_read(r, ids->v[i], &c)) {
			sb_release(&m);
			return -1;
		}
		if (message_add_lines(c.msg, strlen(c.msg), lines, &m)) {
			if (p->first < 0)
				p->first = (long)i;
			argv_push(&p->msgs, sb_str(&m));
			got++;
		} else {
			argv_push(&p->msgs, "");
		}
		cmeta_release(&c);
	}
	for (i = p->first < 0 ? ids->n : (size_t)p->first; i < ids->n; i++) {
		p->s[p->ns++].pick = ids->v[i];
		if (*p->msgs.v[i])
			p->s[p->ns++].msg = p->msgs.v[i];
	}
	sb_release(&m);
	return got;
}

static int refuse(struct repo *r)
{
	bool known;
	char *b;

	if (rebase_in_progress(r))
		return repo_err(r, REBASE_BUSY_MSG);
	if (op_in_progress(r))
		return repo_err(r, OP_BUSY_MSG);
	if (repo_config_bool(r, "commit.gpgsign", false))
		return repo_err(r, "commits are signed with gpg: change the "
				   "messages with git rebase");
	b = repo_head_branch(r, &known);
	if (!b)
		return repo_err(r, "HEAD is not on a branch");
	free(b);
	return 0;
}

/* The commits of ids from first on written again with the steps s. */
static int rewrite(struct repo *r, const struct argv *ids, long first,
		   struct tseq_step *s, size_t ns)
{
	char *head = repo_rev(r, "HEAD"), *onto, *was = NULL, *now = NULL;
	struct strbuf tip = STRBUF_INIT;
	int rc = -1;

	if (first < 0 || (size_t)first >= ids->n || !ids->v) {
		free(head);
		return repo_err(r, "nothing to change");
	}
	sb_addf(&tip, "%s^", ids->v[first]);
	onto = first ? xstrdup(ids->v[first - 1]) : repo_rev(r, tip.buf);
	if (!head || !onto) {
		repo_err(r, "cannot change the root commit");
		goto out;
	}
	rc = tseq_run(r, onto, s, ns, &tip);
	if (rc > 0)
		repo_err(r, "a commit cannot be written again as it is (an "
			    "encoding): change the messages with git rebase");
	if (rc)
		goto out;
	/* only the messages changed */
	was = repo_tree(r, head);
	now = repo_tree(r, tip.buf);
	if (!was || !now || strcmp(was, now)) {
		tseq_drop(r);
		rc = repo_err(r, "the series would change: nothing changed");
		goto out;
	}
	rc = tseq_finish(r, head, tip.buf, "carve: trailers");
out:
	free(head);
	free(onto);
	free(was);
	free(now);
	sb_release(&tip);
	return rc;
}

/* lines added to the commits of ids that want takes (NULL: all). */
static int add_to(struct repo *r, const struct argv *ids,
		  const struct argv *want, const struct argv *lines,
		  struct strbuf *msg)
{
	struct rw_plan p = { NULL, 0, ARGV_INIT, -1 };
	long got;
	size_t i;
	int rc;

	for (i = 0; want && i < want->n; i++)
		if (!in_ids(want->v[i], ids))
			return repo_err(r,
					"%.7s is not a commit of HEAD's "
					"first parents",
					want->v[i]);
	got = plan(r, ids, want, lines, &p);
	rc = got < 0 ? -1 : 0;
	if (got > 0 && p.first >= 0)
		rc = rewrite(r, ids, p.first, p.s, p.ns);
	if (!rc && got)
		sb_addf(msg, "added to %ld commit%s: %s", got,
			got == 1 ? "" : "s", lines->n ? lines->v[0] : "");
	else if (!rc)
		sb_addf(msg, "%s has it already",
			want && want->n == 1 ? "the commit" : "every commit");
	free(p.s);
	argv_clear(&p.msgs);
	return rc;
}

int commits_add_lines(struct repo *r, const char *const *ids, size_t n,
		      const struct argv *lines, struct strbuf *msg)
{
	struct argv chain_ids = ARGV_INIT, want = ARGV_INIT;
	int rc = 0;
	size_t i;

	if (!n)
		return repo_err(r, "no commits");
	/* full ids, from the cat-file in use */
	for (i = 0; !rc && i < n; i++) {
		char *id = repo_rev(r, ids[i]);

		if (!id)
			rc = repo_err(r, "no commit '%s'", ids[i]);
		else
			argv_push(&want, id);
		free(id);
	}
	if (!rc)
		rc = refuse(r) || want_ids(r, &want, &chain_ids) ?
			     -1 :
			     add_to(r, &chain_ids, &want, lines, msg);
	argv_clear(&chain_ids);
	argv_clear(&want);
	return rc;
}

int series_signoff(struct repo *r, const char *base, struct strbuf *msg)
{
	struct argv ids = ARGV_INIT, lines = ARGV_INIT;
	struct strbuf m = STRBUF_INIT;
	int rc = -1;

	if (refuse(r) || trailer_lines(r, SOB, NULL, &lines) ||
	    series_ids(r, base, &ids))
		goto out;
	rc = add_to(r, &ids, NULL, &lines, &m);
	if (!rc && !strncmp(sb_str(&m), "added to ", 9))
		sb_addf(msg, "signed off %.*s", (int)strcspn(m.buf + 9, ":"),
			m.buf + 9);
	else if (!rc)
		sb_adds(msg, "every commit of the series is signed off");
out:
	argv_clear(&ids);
	argv_clear(&lines);
	sb_release(&m);
	return rc;
}

/* Whether the trailer token names a person (the kinds of trailers_kinds). */
static bool person_token(const char *token, size_t n)
{
	size_t i;

	for (i = 0; i < ntrailer_kinds; i++)
		if (trailer_kinds[i].value != TV_COMMIT &&
		    trailer_kinds[i].value != TV_TEXT &&
		    strlen(trailer_kinds[i].token) == n &&
		    !strncasecmp(trailer_kinds[i].token, token, n))
			return true;
	return n == 2 && !strncasecmp(token, "Cc", 2);
}

struct person {
	char *who;
	size_t n;
};

static int by_count(const void *a, const void *b)
{
	const struct person *x = a, *y = b;

	if (x->n != y->n)
		return x->n < y->n ? 1 : -1;
	return strcmp(x->who, y->who);
}

static void count_person(struct person **p, size_t *n, size_t *alloc,
			 const char *who, size_t len)
{
	size_t i;

	for (i = 0; i < *n; i++)
		if (strlen((*p)[i].who) == len &&
		    !strncmp((*p)[i].who, who, len)) {
			(*p)[i].n++;
			return;
		}
	ALLOC_GROW(*p, *n + 1, *alloc);
	(*p)[*n].who = xstrndup(who, len);
	(*p)[(*n)++].n = 1;
}

int trailer_people(struct repo *r, size_t count, struct argv *out)
{
	struct strbuf log = STRBUF_INIT;
	size_t n = 0, alloc = 0, i;
	struct person *p = NULL;
	const char *s, *end;
	char num[32];

	snprintf(num, sizeof(num), "-n%zu", count);
	if (git_out(r, &log, "log", "--no-color", num,
		    "--format=%(trailers:unfold,separator=%x1e)", "HEAD", "--",
		    NULL))
		return -1;
	s = sb_str(&log);
	end = s + log.len;
	while (s < end) {
		const char *e = s + strcspn(s, "\x1e\n"), *c, *v;

		c = memchr(s, ':', (size_t)(e - s));
		v = c ? c + 1 : e;
		while (v < e && *v == ' ')
			v++;
		/* people have an email */
		if (c && person_token(s, (size_t)(c - s)) &&
		    memchr(v, '@', (size_t)(e - v)) && e[-1] == '>')
			count_person(&p, &n, &alloc, v, (size_t)(e - v));
		s = e < end ? e + 1 : e;
	}
	qsort(p, n, sizeof(*p), by_count);
	for (i = 0; i < n; i++) {
		argv_push(out, p[i].who);
		free(p[i].who);
	}
	free(p);
	sb_release(&log);
	return 0;
}
