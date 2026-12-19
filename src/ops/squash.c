// SPDX-License-Identifier: MIT
/*
 * squash, as git rebase --autosquash does it, amend! too on any git, with
 * the tree of the series kept.
 */
#include "ops/squash.h"
#include "shared/publish.h"
#include "shared/trailers.h"
#include "shared/rewrite.h"
#include "shared/treeseq.h"
#include "ops/series.h"
#include "shared/opstate.h"
#include "shared/rebase.h"
#include "base/spawn.h"
#include "base/catfile.h"
#include "ops/fixup.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * The commits of the series into p (base..HEAD, or the Series pane's range
 * with base NULL), oldest first, with p->tip. One git.
 */
static int squash_list(struct repo *r, const char *base, struct squash_plan *p);

/* The index of the commit id (whole) in p, or -1. */
static long squash_index(const struct squash_plan *p, const char *id);

/*
 * Rebase the series from commit first with todo, after the operation has
 * written its state (op, target, tip and expect-tree for a tree kept).
 * flags are rebase_start's. The work tree is saved and put back. A stop
 * says what stopped.
 * Returns as squash_run.
 */
static int todo_rebase(struct repo *r, const char *first,
		       const struct strbuf *todo, unsigned int flags,
		       const char *what);

/* The todo line that gives the commit before it a message from a file. */
#define AMEND_EXEC "exec git commit -q --amend --no-verify --allow-empty -F "

/*
 * "fixup! ", "amend! ", "squash! " (repeated too) off a subject; *kind
 * the first one ('f', 'a', 's'), 0 for none, as git's autosquash reads
 * them.
 */
static const char *strip_fixup(const char *s, char *kind)
{
	*kind = 0;
	for (;;) {
		char k = starts_with(s, "fixup! ")  ? 'f' :
			 starts_with(s, "amend! ")  ? 'a' :
			 starts_with(s, "squash! ") ? 's' :
						      0;

		if (!k)
			return s;
		if (!*kind)
			*kind = k;
		s += k == 's' ? 8 : 7;
	}
}

static bool is_hex_prefix(const char *s, const char *id)
{
	size_t n = strlen(s);

	if (n < 4 || n > 40 || strspn(s, "0123456789abcdef") != n)
		return false;
	return !strncmp(s, id, n);
}

/*
 * The target of fixup i, an index below i or -1 for none, as git finds it.
 * That is the oldest commit with that subject, else the commit the subject
 * is an id prefix of, else the oldest whose subject starts with it.
 */
static long sq_target(const struct squash_plan *p, size_t i)
{
	const char *t;
	char kind;
	size_t j;

	t = strip_fixup(p->c[i].subject, &kind);

	for (j = 0; j < i; j++)
		if (!p->c[j].kind && !strcmp(p->c[j].subject, t))
			return (long)j;
	for (j = 0; j < i; j++)
		if (!p->c[j].kind && is_hex_prefix(t, p->c[j].id))
			return (long)j;
	for (j = 0; j < i; j++)
		if (!p->c[j].kind && *t && starts_with(p->c[j].subject, t))
			return (long)j;
	return -1;
}

/* Single-quoted for sh. */
static void sq_quote(struct strbuf *sb, const char *s)
{
	sb_addch(sb, '\'');
	for (; *s; s++) {
		if (*s == '\'')
			sb_adds(sb, "'\\''");
		else
			sb_addch(sb, *s);
	}
	sb_addch(sb, '\'');
}

void squash_plan_release(struct squash_plan *p)
{
	size_t i;

	for (i = 0; i < p->n; i++) {
		free(p->c[i].id);
		free(p->c[i].subject);
		free(p->c[i].body);
		free(p->c[i].cid);
	}
	free(p->c);
	free(p->tip);
	free(p->msg);
	sb_release(&p->todo);
	sb_release(&p->left);
	memset(p, 0, sizeof(*p));
}

/*
 * The commits of the series into p, oldest first, and p->tip. The series
 * is base..HEAD, or else series_revs. Returns -1 with nothing in p.
 */
/* The Change-Id of the message msg (len bytes), NULL for none. */
static char *change_id_of(const char *msg, size_t len)
{
	struct strbuf id = STRBUF_INIT;
	char *v = NULL;

	if (trailers_change_id(msg, len, &id))
		v = xstrdup(id.buf);
	sb_release(&id);
	return v;
}

/*
 * *msg with the Change-Id of commit t only, as Gerrit knows the result by
 * the target's id. A message joined from several, or an amend!'s that a
 * hook gave an id of its own, keeps the target's.
 */
static void keep_target_id(const struct squash_plan *p, long t, char **msg)
{
	struct strbuf out = STRBUF_INIT;

	if (!*msg || t < 0 || !p->c[t].cid)
		return;
	message_keep_change_id(*msg, p->c[t].cid, &out);
	free(*msg);
	*msg = sb_detach(&out);
}

static int squash_list(struct repo *r, const char *base, struct squash_plan *p)
{
	struct strbuf out = STRBUF_INIT, range = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	const char *pos, *end;
	size_t alloc = 0;
	int rc = -1;

	memset(p, 0, sizeof(*p));
	p->tip = repo_rev(r, "HEAD");
	if (!p->tip)
		return repo_err(r, "no commits yet");
	/*
	 * The series, base..HEAD or else series_revs, since the squash
	 * starts at the oldest target anyway. One git gives id, parents,
	 * subject and message of each, newest first.
	 */
	argv_pushl(&a, "log", "--no-color", "--first-parent",
		   "--format=%x1e%H %P%x1f%s%x1f%B", NULL);
	if (base) {
		sb_addf(&range, "%s..HEAD", base);
		argv_push(&a, range.buf);
	} else {
		series_revs(r, &a, NULL);
	}
	argv_push(&a, "--");
	if (run_git(&a, NULL, &out, NULL)) {
		repo_err(r, SERIES_LIST_ERR);
		goto out;
	}
	/* the records come newest first and are stored oldest first */
	for (end = sb_str(&out) + out.len; end > sb_str(&out);) {
		const char *rec, *rec_end = end, *us1, *us2, *sp;
		struct squash_commit *c;

		pos = end;
		while (pos > sb_str(&out) && pos[-1] != '\x1e')
			pos--;
		rec = pos;
		end = pos > sb_str(&out) ? pos - 1 : pos;
		us1 = memchr(rec, '\x1f', (size_t)(rec_end - rec));
		us2 = us1 ? memchr(us1 + 1, '\x1f',
				   (size_t)(rec_end - us1 - 1)) :
			    NULL;
		if (!us2)
			continue;
		ALLOC_GROW(p->c, p->n + 1, alloc);
		c = &p->c[p->n++];
		memset(c, 0, sizeof(*c));
		sp = memchr(rec, ' ', (size_t)(us1 - rec));
		c->id = xstrndup(rec,
				 sp ? (size_t)(sp - rec) : (size_t)(us1 - rec));
		for (; sp && sp < us1;
		     sp = memchr(sp + 1, ' ', (size_t)(us1 - sp - 1)))
			c->nparents++;
		c->subject = xstrndup(us1 + 1, (size_t)(us2 - us1 - 1));
		strip_fixup(c->subject, &c->kind);
		c->cid = change_id_of(us2 + 1, (size_t)(rec_end - us2 - 1));
		if (c->kind == 'a') {
			const char *msg = us2 + 1, *rest;
			/* the new message follows the subject's paragraph */
			struct strbuf b = STRBUF_INIT;
			size_t bl;

			sb_add(&b, msg, (size_t)(rec_end - msg));
			rest = strstr(sb_str(&b), "\n\n");
			c->body = xstrdup(rest ? rest + 2 : "");
			sb_release(&b);
			bl = strlen(c->body);
			while (bl && (c->body[bl - 1] == '\n' ||
				      c->body[bl - 1] == ' '))
				c->body[--bl] = '\0';
			if (!bl)
				c->kind = 'f'; /* no message, a fixup */
		}
	}
	if (!p->n) {
		repo_err(r, "no commits in %s", base ? range.buf : "HEAD");
		goto out;
	}
	rc = 0;
out:
	if (rc)
		squash_plan_release(p);
	argv_clear(&a);
	sb_release(&out);
	sb_release(&range);
	return rc;
}

/* Whether a commit from first on is a merge, said in r->err. */
static bool merge_from(struct repo *r, const struct squash_plan *p,
		       size_t first)
{
	size_t i;

	for (i = first; i < p->n; i++) {
		if (p->c[i].nparents > 1) {
			repo_err(r,
				 "%.7s is a merge commit: squash needs a "
				 "series without merges",
				 p->c[i].id);
			return true;
		}
	}
	return false;
}

int squash_plan(struct repo *r, const char *base, struct squash_plan *p)
{
	size_t i, nmsg = 0;
	long first = -1;
	int rc = -1;

	if (squash_list(r, base, p))
		return -1;
	for (i = 0; i < p->n; i++) {
		p->c[i].target = p->c[i].kind ? sq_target(p, i) : -1;
		if (p->c[i].kind && p->c[i].target < 0) {
			sb_addf(&p->left, "%.7s %s\n", p->c[i].id,
				p->c[i].subject);
			p->c[i].kind = 0; /* stays where it is */
			continue;
		}
		if (p->c[i].kind) {
			p->nfix++;
			if (first < 0 || p->c[i].target < first)
				first = p->c[i].target;
		}
		if (p->c[i].kind == 'a')
			keep_target_id(p, p->c[i].target, &p->c[i].body);
	}
	if (first < 0) {
		repo_err(r, "no fixup!, amend! or squash! commit to squash%s",
			 p->left.len ? " (none has its commit in the series)" :
				       "");
		goto out;
	}
	if (merge_from(r, p, (size_t)first))
		goto out;
	/* the todo has each commit, then its fixups in their order */
	p->first = (size_t)first;
	for (i = (size_t)first; i < p->n; i++) {
		bool any = false;
		size_t j;

		if (p->c[i].kind)
			continue;
		sb_addf(&p->todo, "pick %s\n", p->c[i].id);
		for (j = i + 1; j < p->n; j++) {
			char name[32], *path;

			if (!p->c[j].kind || p->c[j].target != (long)i)
				continue;
			any = true;
			sb_addf(&p->todo, "%s %s\n",
				p->c[j].kind == 's' ? "squash" : "fixup",
				p->c[j].id);
			if (p->c[j].kind != 'a')
				continue;
			/* amend!: its message replaces the commit's */
			p->c[j].msg = (int)++nmsg;
			snprintf(name, sizeof(name), "squash-msg-%zu", nmsg);
			path = carve_path(r, name);
			sb_adds(&p->todo, AMEND_EXEC);
			sq_quote(&p->todo, path);
			sb_addch(&p->todo, '\n');
			free(path);
		}
		p->ntargets += any;
	}
	rc = 0;
out:
	if (rc)
		squash_plan_release(p);
	return rc;
}

/*
 * The squash made on trees without a rebase (treeseq.h), where it does
 * the same: no squash! commit, and git commit makes nothing else of a new
 * message. The series' tree stays, so only the branch moves. Returns as
 * tseq_run.
 */
static int squash_fast(struct repo *r, const struct squash_plan *p)
{
	char *branch = fast_branch(r), *onto = NULL, *was = NULL, *now = NULL;
	struct strbuf tip = STRBUF_INIT;
	bool msgs = p->msg != NULL;
	struct tseq_step *s = NULL;
	size_t i, j, n = 0;
	int rc = 1;

	if (!branch)
		goto out;
	for (i = p->first; i < p->n; i++) {
		if (p->c[i].kind == 's')
			goto out;
		msgs |= p->c[i].kind == 'a';
	}
	if (msgs && !commit_as_git(r))
		goto out;
	/* as the todo: each commit, its fixups, and a squash into's message */
	s = xcalloc(p->n - p->first + 1, sizeof(*s));
	for (i = p->first; i < p->n; i++) {
		if (p->c[i].kind)
			continue;
		s[n++].pick = p->c[i].id;
		for (j = i + 1; j < p->n; j++) {
			if (!p->c[j].kind || p->c[j].target != (long)i)
				continue;
			s[n].change = p->c[j].id;
			if (p->c[j].kind == 'a')
				s[n].msg = p->c[j].body;
			n++;
		}
		if (i == p->first && p->msg)
			s[n++].msg = p->msg;
	}
	sb_addf(&tip, "%s^", p->c[p->first].id);
	onto = repo_rev(r, tip.buf);
	rc = onto ? tseq_run(r, onto, s, n, &tip) : -1;
	if (rc)
		goto out;
	/* the series' content stays */
	was = repo_tree(r, p->tip);
	now = repo_tree(r, tip.buf);
	if (!was || !now || strcmp(was, now)) {
		tseq_drop(r);
		rc = 1;
		goto out;
	}
	rc = tseq_finish(r, p->tip, tip.buf, "carve: squash");
	if (!rc)
		repo_status_paths(r, NULL, 0);
out:
	if (rc > 0)
		sb_reset(&r->err);
	free(branch);
	free(onto);
	free(was);
	free(now);
	free(s);
	sb_release(&tip);
	return rc;
}

/*
 * A squash that failed after it saved the work tree: abort puts the files
 * back, with git's reason kept as the error.
 */
static void give_up(struct repo *r)
{
	struct strbuf why = STRBUF_INIT;

	sb_adds(&why, sb_str(&r->err));
	series_abort(r);
	sb_reset(&r->err);
	sb_adds(&r->err, sb_str(&why));
	sb_release(&why);
}

/*
 * The rebase of the series from first with the todo given, after the
 * state of the operation is written: the work tree saved and cleaned, and
 * put back when the rebase is done. Returns as squash_run.
 */
static int todo_rebase(struct repo *r, const char *first,
		       const struct strbuf *todo, unsigned int flags,
		       const char *what)
{
	struct strbuf seq = STRBUF_INIT;
	char *path = NULL;
	int rc = -1;

	if (state_write(r, "squash-todo", todo->buf, todo->len)) {
		state_remove(r);
		goto out;
	}
	/* the todo is ours and replaces git's list */
	path = carve_path(r, "squash-todo");
	sb_adds(&seq, "cp ");
	sq_quote(&seq, path);
	sb_adds(&seq, " \"$1\" #");
	/*
	 * the work tree as it is, put back after the rebase (a clean one
	 * stays as it is)
	 */
	rc = save_worktree(r);
	if (rc < 0) {
		state_remove(r);
		goto out;
	}
	if (!rc && git_quiet(r, "reset", "-q", "--hard", NULL)) {
		/* the saved files go back, and the snapshot with them */
		give_up(r);
		rc = -1;
		goto out;
	}
	rc = rebase_from(r, first, seq.buf, flags);
	if (rc == 1) {
		rc = rebase_stopped(r, what);
	} else if (rc < 0) {
		series_abort(r);
		rc = -1;
	} else {
		rc = fixup_finish(r);
	}
out:
	free(path);
	sb_release(&seq);
	return rc;
}

int squash_run(struct repo *r, struct squash_plan *p)
{
	struct strbuf seq = STRBUF_INIT;
	size_t i, nmsg = 0;
	char *tree = NULL;
	int rc = -1;

	if (rebase_in_progress(r))
		return repo_err(r, REBASE_BUSY_MSG);
	if (op_in_progress(r))
		return repo_err(r, OP_BUSY_MSG);
	if (publish_refuse_from(r, p->c[p->first].id))
		return -1;
	rc = squash_fast(r, p);
	if (rc <= 0)
		return rc;
	rc = -1;
	/* the same content in other commits, and the tree must not change */
	sb_addf(&seq, "%s^{tree}", p->tip);
	tree = repo_rev(r, seq.buf);
	if (!tree || state_str_set(r, "op", "squash") ||
	    state_str_set(r, "target", p->c[p->first].id) ||
	    state_str_set(r, "tip", p->tip) ||
	    state_str_set(r, "cached", "1") ||
	    state_str_set(r, "expect-tree", tree))
		goto fail;
	/* each amend! message under the number the todo has for it */
	for (i = p->first; i < p->n; i++) {
		char name[32];

		if (p->c[i].kind != 'a' || !p->c[i].msg)
			continue;
		snprintf(name, sizeof(name), "squash-msg-%d", p->c[i].msg);
		if (state_write(r, name, p->c[i].body, strlen(p->c[i].body)))
			goto fail;
		if ((size_t)p->c[i].msg > nmsg)
			nmsg = (size_t)p->c[i].msg;
	}
	/* squash into: the message of the result, after the amend! ones */
	if (p->msg) {
		char name[32];

		snprintf(name, sizeof(name), "squash-msg-%zu", ++nmsg);
		if (state_write(r, name, p->msg, strlen(p->msg)))
			goto fail;
	}
	rc = todo_rebase(r, p->c[p->first].id, &p->todo, 0, "the squash");
	goto out;
fail:
	state_remove(r);
out:
	free(tree);
	sb_release(&seq);
	return rc;
}

void squash_describe(const struct squash_plan *p, struct strbuf *out)
{
	size_t i;

	for (i = p->first; i < p->n; i++)
		if (p->c[i].kind)
			sb_addf(out, "%.7s %s -> %.7s %s\n", p->c[i].id,
				p->c[i].subject, p->c[p->c[i].target].id,
				p->c[p->c[i].target].subject);
	if (p->left.len)
		sb_addf(out, "kept (no commit of theirs in the series):\n%s",
			p->left.buf);
}

void squash_summary(const struct squash_plan *p, struct strbuf *out)
{
	sb_addf(out, "squashed %d fixup%s into %d commit%s", p->nfix,
		p->nfix == 1 ? "" : "s", p->ntargets,
		p->ntargets == 1 ? "" : "s");
}

/*
 * The full ids of target and then of ids (n), one git. Returns them in a
 * vector of n + 1, or NULL with the error in r->err.
 */
static char **full_ids(struct repo *r, const char *target,
		       const char *const *ids, size_t n)
{
	struct strbuf out = STRBUF_INIT, e = STRBUF_INIT;
	const char *pos, *end, *l;
	struct argv a = ARGV_INIT;
	size_t i, len, k = 0;
	char **v = NULL;

	argv_push(&a, "rev-parse");
	for (i = 0; i <= n; i++) {
		struct strbuf spec = STRBUF_INIT;

		sb_addf(&spec, "%s^{commit}", i ? ids[i - 1] : target);
		argv_push(&a, spec.buf);
		sb_release(&spec);
	}
	if (run_git(&a, NULL, &out, &e)) {
		repo_err(r, "not a commit of yours: %s",
			 e.len ? sb_str(&e) : "?");
		goto out;
	}
	v = xcalloc(n + 1, sizeof(*v));
	pos = sb_str(&out);
	end = pos + out.len;
	while (k <= n && (l = next_line(&pos, end, &len)))
		v[k++] = xstrndup(l, len);
	if (k <= n) {
		for (i = 0; i < k; i++)
			free(v[i]);
		free(v);
		v = NULL;
		repo_err(r, "cannot read the commits asked for");
	}
out:
	argv_clear(&a);
	sb_release(&out);
	sb_release(&e);
	return v;
}

static void free_ids(char **v, size_t n)
{
	size_t i;

	for (i = 0; v && i < n; i++)
		free(v[i]);
	free(v);
}

static long squash_index(const struct squash_plan *p, const char *id)
{
	size_t i;

	for (i = 0; i < p->n; i++)
		if (!strcmp(p->c[i].id, id))
			return (long)i;
	return -1;
}

int squash_into_plan(struct repo *r, const char *target, const char *const *ids,
		     size_t n, const char *msg, struct squash_plan *p)
{
	long t = -1;
	int rc = -1;
	size_t i;
	char **v;

	memset(p, 0, sizeof(*p));
	if (!n)
		return repo_err(r, "no commit to squash");
	v = full_ids(r, target, ids, n);
	if (!v)
		return -1;
	if (squash_list(r, NULL, p))
		goto out;
	for (i = 0; i < p->n; i++)
		p->c[i].kind = 0;
	t = squash_index(p, v[0]);
	/* out of the series for being published: say so */
	if (t < 0 && !publish_refuse_from(r, v[0]))
		repo_err(r, NOT_IN_SERIES, v[0]);
	if (t < 0)
		goto out;
	for (i = 1; i <= n; i++) {
		long k = squash_index(p, v[i]);

		if (k < 0) {
			repo_err(r, NOT_IN_SERIES, v[i]);
			goto out;
		}
		if (k <= t) {
			repo_err(r,
				 "%.7s is not newer than %.7s: commits are "
				 "squashed into an older one",
				 v[i], v[0]);
			goto out;
		}
		if (!p->c[k].kind)
			p->nfix++;
		p->c[k].kind = 'f';
		p->c[k].target = t;
	}
	if (merge_from(r, p, (size_t)t))
		goto out;
	p->first = (size_t)t;
	p->ntargets = 1;
	squash_into_set_message(r, p, msg);
	rc = 0;
out:
	if (rc)
		squash_plan_release(p);
	free_ids(v, n + 1);
	return rc;
}

int squash_into_message(struct repo *r, const struct squash_plan *p,
			struct strbuf *out)
{
	struct argv a = ARGV_INIT;
	size_t i;
	int rc;

	/* the target and the commits squashed, in this order */
	argv_pushl(&a, "log", "--no-walk=unsorted", "--format=%B",
		   p->c[p->first].id, NULL);
	for (i = p->first + 1; i < p->n; i++)
		if (p->c[i].kind)
			argv_push(&a, p->c[i].id);
	argv_push(&a, "--");
	rc = run_git(&a, NULL, out, NULL) ?
		     repo_err(r, "cannot read the messages") :
		     0;
	argv_clear(&a);
	/* the target's Change-Id only, as the result keeps it */
	if (!rc && p->c[p->first].cid) {
		char *m = sb_detach(out);

		keep_target_id(p, (long)p->first, &m);
		sb_adds(out, m);
		free(m);
	}
	return rc;
}

void squash_into_set_message(struct repo *r, struct squash_plan *p,
			     const char *msg)
{
	size_t i, j;

	free(p->msg);
	p->msg = msg ? xstrdup(msg) : NULL;
	keep_target_id(p, (long)p->first, &p->msg);
	sb_reset(&p->todo);
	/* the target, the commits squashed in their order, then the rest */
	for (i = p->first; i < p->n; i++) {
		if (p->c[i].kind)
			continue;
		sb_addf(&p->todo, "pick %s\n", p->c[i].id);
		if (i != p->first)
			continue;
		for (j = i + 1; j < p->n; j++)
			if (p->c[j].kind)
				sb_addf(&p->todo, "fixup %s\n", p->c[j].id);
		if (p->msg) {
			char *path = carve_path(r, "squash-msg-1");

			sb_adds(&p->todo, AMEND_EXEC);
			sq_quote(&p->todo, path);
			sb_addch(&p->todo, '\n');
			free(path);
		}
	}
}

void squash_into_summary(const struct squash_plan *p, struct strbuf *out)
{
	const struct squash_commit *t = &p->c[p->first];

	sb_addf(out, "squashed %d commit%s into %.7s %s", p->nfix,
		p->nfix == 1 ? "" : "s", t->id, t->subject);
}
