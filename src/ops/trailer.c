// SPDX-License-Identifier: MIT
/*
 * Trailers on the message being written and on commits. Commits whose
 * messages change and nothing else are made again on their own trees with
 * one git fast-import (treeseq.h) and no merge: one git lists the commits,
 * the cat-file in use reads them, one writes them and one moves the
 * branch, whatever their number.
 */
#include "ops/trailer.h"
#include "shared/publish.h"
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
	{ SOB, TV_PERSON },	      { "Reviewed-by", TV_PERSON },
	{ "Tested-by", TV_PERSON },   { "Acked-by", TV_PERSON },
	{ "Reported-by", TV_PERSON }, { "Suggested-by", TV_PERSON },
	{ CODEV, TV_PERSON },	      { "Fixes", TV_COMMIT },
	{ "Link", TV_TEXT },	      { "Closes", TV_TEXT },
};
const size_t ntrailer_kinds = sizeof(trailer_kinds) / sizeof(*trailer_kinds);

bool trailer_person_ok(const char *s)
{
	const char *lt = strchr(s, '<'), *at, *p;

	/* a name before the address */
	for (p = s; p < (lt ? lt : s) && (*p == ' ' || *p == '\t'); p++)
		;
	if (!lt || p == lt || memchr(s, '>', (size_t)(lt - s)))
		return false;
	/* one <local@domain> that ends it, without spaces or brackets */
	at = strchr(lt, '@');
	if (!at || at == lt + 1 || at[1] == '>' || at[1] == '\0')
		return false;
	for (p = lt + 1; *p != '>'; p++)
		if (!*p || *p == '<' || *p == ' ' || *p == '\t' ||
		    (*p == '@' && p != at))
			return false;
	return !p[1];
}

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
	/* without a value your own, as git commit -s signs off */
	if (!strcmp(k->token, SOB) && (!value || !*value)) {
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
	if (k->value == TV_PERSON && !trailer_person_ok(value))
		return repo_err(r, TRAILER_NOT_PERSON, k->token, value);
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

/* What happens to each message: lines added, or with none a tidy. */
struct msg_edit {
	const struct argv *lines;
	char *me;		/* your Signed-off-by, NULL when unknown */
	const char *order;	/* carve.trailerOrder, or NULL */
	struct strbuf *preview; /* the new blocks, instead of a rewrite */
	long untidy;		/* messages lines left out of order */
};

static void edit_init(struct repo *r, struct msg_edit *e,
		      const struct argv *lines, struct strbuf *preview)
{
	e->lines = lines;
	e->me = signoff_line(r);
	sb_reset(&r->err); /* without one, yours is not put last */
	e->order = repo_config(r, "carve.trailerOrder");
	e->preview = preview;
	e->untidy = 0;
}

static bool apply_edit(struct msg_edit *e, const char *msg, size_t len,
		       struct strbuf *out)
{
	struct strbuf t = STRBUF_INIT;
	bool changed;

	if (!e->lines)
		return trailers_tidy(msg, len, e->me, e->order, out);
	changed = message_add_lines(msg, len, e->lines, out);
	if (changed && trailers_tidy(out->buf, out->len, e->me, e->order, &t))
		e->untidy++;
	sb_release(&t);
	return changed;
}

int draft_add_lines(struct repo *r, const struct argv *lines,
		    struct strbuf *msg)
{
	struct strbuf d = STRBUF_INIT, out = STRBUF_INIT;
	int rc = draft_read(r, &d);
	struct msg_edit e;

	edit_init(r, &e, lines, NULL);
	if (!rc && apply_edit(&e, d.buf, d.len, &out))
		rc = draft_write(r, out.buf, out.len);
	else if (!rc)
		sb_adds(msg, "the message has it already");
	if (!rc && !msg->len)
		sb_addf(msg, "added %s%s", lines->n ? lines->v[0] : "",
			e.untidy ? " (out of order now: tidy the trailers "
				   "from the trailer menu)" :
				   "");
	free(e.me);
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

/* The new trailer block of commit id, its message now m, for the preview. */
static void tidy_preview(struct strbuf *pv, const char *id, const char *m)
{
	size_t n = strcspn(m, "\n"), len = strlen(m);
	struct trailers t;
	const char *p, *e;

	trailers_parse(m, len, &t);
	sb_addf(pv, "%.7s %.*s\n", id, (int)n, m);
	for (p = m + t.start; p < m + t.end; p = e + 1) {
		e = strchr(p, '\n');
		if (!e)
			e = m + t.end;
		sb_addf(pv, "    %.*s\n", (int)(e - p), p);
	}
	trailers_release(&t);
}

/*
 * The rewrite of the commits of ids that want takes (all for a NULL want)
 * into p. Returns how many change, -1 on errors.
 */
static long plan(struct repo *r, const struct argv *ids,
		 const struct argv *want, struct msg_edit *e, struct rw_plan *p)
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
		if (apply_edit(e, c.msg, strlen(c.msg), &m)) {
			if (p->first < 0)
				p->first = (long)i;
			argv_push(&p->msgs, sb_str(&m));
			if (e->preview)
				tidy_preview(e->preview, ids->v[i], sb_str(&m));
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
	if (publish_refuse_from(r, ids->v[first])) {
		free(head);
		sb_release(&tip);
		return -1;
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

/* What edit_to did, into msg. */
static void tell_done(const struct msg_edit *e, long got, bool one,
		      struct strbuf *msg)
{
	if (!e->lines && got)
		sb_addf(msg, "%s the trailers of %ld commit%s",
			e->preview ? "tidies" : "tidied", got,
			got == 1 ? "" : "s");
	else if (!e->lines)
		sb_addf(msg, "the trailers of %s are tidy",
			one ? "the commit" : "every commit");
	else if (got)
		sb_addf(msg, "added to %ld commit%s: %s", got,
			got == 1 ? "" : "s", e->lines->n ? e->lines->v[0] : "");
	else
		sb_addf(msg, "%s has it already",
			one ? "the commit" : "every commit");
	if (e->untidy)
		sb_adds(msg, " (out of order now: tidy the trailers from the "
			     "trailer menu)");
}

/* e on the commits of ids that want takes (NULL: all). */
static int edit_to(struct repo *r, const struct argv *ids,
		   const struct argv *want, struct msg_edit *e,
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
	got = plan(r, ids, want, e, &p);
	rc = got < 0 ? -1 : 0;
	if (got > 0 && p.first >= 0 && !e->preview)
		rc = rewrite(r, ids, p.first, p.s, p.ns);
	if (!rc)
		tell_done(e, got, want && want->n == 1, msg);
	free(p.s);
	argv_clear(&p.msgs);
	return rc;
}

/* e on the commits ids, first-parent commits of HEAD on a branch. */
static int commits_edit(struct repo *r, const char *const *ids, size_t n,
			struct msg_edit *e, struct strbuf *msg)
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
			     edit_to(r, &chain_ids, &want, e, msg);
	argv_clear(&chain_ids);
	argv_clear(&want);
	return rc;
}

int commits_add_lines(struct repo *r, const char *const *ids, size_t n,
		      const struct argv *lines, struct strbuf *msg)
{
	struct msg_edit e;
	int rc;

	edit_init(r, &e, lines, NULL);
	rc = commits_edit(r, ids, n, &e, msg);
	free(e.me);
	return rc;
}

int commits_tidy(struct repo *r, const char *const *ids, size_t n,
		 struct strbuf *preview, struct strbuf *msg)
{
	struct msg_edit e;
	int rc;

	edit_init(r, &e, NULL, preview);
	rc = commits_edit(r, ids, n, &e, msg);
	free(e.me);
	return rc;
}

bool message_tidy(struct repo *r, const char *msg, size_t len,
		  struct strbuf *out)
{
	struct msg_edit e;
	bool changed;

	edit_init(r, &e, NULL, NULL);
	changed = apply_edit(&e, msg, len, out);
	free(e.me);
	return changed;
}

int draft_tidy(struct repo *r, struct strbuf *msg)
{
	struct strbuf d = STRBUF_INIT, out = STRBUF_INIT;
	int rc = draft_read(r, &d);

	if (!rc && message_tidy(r, d.buf, d.len, &out)) {
		rc = draft_write(r, out.buf, out.len);
		sb_adds(msg, "tidied the trailers");
	} else if (!rc) {
		sb_adds(msg, "the trailers are tidy");
	}
	sb_release(&d);
	sb_release(&out);
	return rc;
}

/* "signed off 2 commits" from "added to 2 commits: ...", else none. */
static void said_signed(const struct strbuf *m, const char *none,
			struct strbuf *msg)
{
	const char *b = sb_str(m);

	if (!strncmp(b, "added to ", 9))
		sb_addf(msg, "signed off %.*s", (int)strcspn(b + 9, ":"),
			b + 9);
	else
		sb_adds(msg, none);
}

int commits_lines_wanted(struct repo *r, const char *const *ids, size_t n,
			 const struct argv *lines, struct argv *out)
{
	struct strbuf m = STRBUF_INIT;
	struct msg_edit e;
	struct cmeta c;
	int rc = 0;
	size_t i;

	edit_init(r, &e, lines, NULL);
	for (i = 0; i < n && !rc; i++) {
		rc = cmeta_read(r, ids[i], &c);
		sb_reset(&m);
		if (!rc && apply_edit(&e, c.msg, strlen(c.msg), &m))
			argv_push(out, ids[i]);
		if (!rc)
			cmeta_release(&c);
	}
	free(e.me);
	sb_release(&m);
	return rc ? -1 : 0;
}

int commits_signoff_wanted(struct repo *r, const char *const *ids, size_t n,
			   struct argv *out)
{
	struct argv lines = ARGV_INIT;
	int rc = trailer_lines(r, SOB, NULL, &lines) ?
			 -1 :
			 commits_lines_wanted(r, ids, n, &lines, out);

	argv_clear(&lines);
	return rc;
}

int commits_signoff(struct repo *r, const char *const *ids, size_t n,
		    struct strbuf *msg)
{
	struct argv lines = ARGV_INIT;
	struct strbuf m = STRBUF_INIT;
	int rc;

	rc = trailer_lines(r, SOB, NULL, &lines) ?
		     -1 :
		     commits_add_lines(r, ids, n, &lines, &m);
	if (!rc)
		said_signed(&m,
			    n == 1 ? "it is signed off" : "they are signed off",
			    msg);
	argv_clear(&lines);
	sb_release(&m);
	return rc;
}

int series_signoff(struct repo *r, const char *base, struct strbuf *msg)
{
	struct argv ids = ARGV_INIT, lines = ARGV_INIT;
	struct strbuf m = STRBUF_INIT;
	struct msg_edit e;
	int rc = -1;

	if (refuse(r) || trailer_lines(r, SOB, NULL, &lines) ||
	    series_ids(r, base, &ids))
		goto out;
	edit_init(r, &e, &lines, NULL);
	rc = edit_to(r, &ids, NULL, &e, &m);
	free(e.me);
	if (!rc)
		said_signed(&m, "every commit of the series is signed off",
			    msg);
out:
	argv_clear(&ids);
	argv_clear(&lines);
	sb_release(&m);
	return rc;
}
