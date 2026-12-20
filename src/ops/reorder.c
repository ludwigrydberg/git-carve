// SPDX-License-Identifier: MIT
/*
 * A whole commit of the series dropped or moved (reorder.h).
 */
#include "ops/reorder.h"
#include "ops/movefast.h"
#include "read/status.h"
#include "shared/opstate.h"
#include "shared/publish.h"
#include "shared/rebase.h"
#include "shared/rewrite.h"
#include "shared/treeseq.h"
#include "base/catfile.h"
#include "base/spawn.h"

#include <stdlib.h>
#include <string.h>

/* The commits from first as the drop or move makes them, oldest first. */
static void make_order(struct reorder *p)
{
	size_t i, n = p->s.n, at = p->at;
	long onto = p->onto;

	p->order = xcalloc(n + 1, sizeof(*p->order));
	if (p->drop) {
		p->first = at;
		for (i = at + 1; i < n; i++)
			p->order[p->norder++] = i;
	} else if (onto < (long)at) {
		/* down: right after onto, the commits between above it */
		p->first = (size_t)(onto + 1);
		p->order[p->norder++] = at;
		for (i = p->first; i < n; i++)
			if (i != at)
				p->order[p->norder++] = i;
	} else {
		/* up: the commits up to onto first, then it */
		p->first = at;
		for (i = at + 1; i <= (size_t)onto; i++)
			p->order[p->norder++] = i;
		p->order[p->norder++] = at;
		for (i = (size_t)onto + 1; i < n; i++)
			p->order[p->norder++] = i;
	}
}

int reorder_plan(struct repo *r, const char *id, const char *onto,
		 struct reorder *p)
{
	char *full = NULL, *dest = NULL, *base = NULL;
	struct strbuf spec = STRBUF_INIT;
	long at, to = -1;
	int rc = -1;
	size_t i;

	memset(p, 0, sizeof(*p));
	p->drop = !onto;
	full = repo_rev(r, id);
	if (!full)
		return repo_err(r, "no commit %s", id);
	if (squash_list(r, NULL, &p->s))
		goto out;
	at = squash_index(&p->s, full);
	if (at < 0) {
		repo_err(r, NOT_IN_SERIES, full);
		goto out;
	}
	p->at = (size_t)at;
	if (onto) {
		dest = repo_rev(r, onto);
		if (!dest) {
			repo_err(r, "no commit %s", onto);
			goto out;
		}
		to = squash_index(&p->s, dest);
		if (to < 0) {
			/* the commit below the series: its start */
			sb_addf(&spec, "%s^", p->s.c[0].id);
			base = repo_rev(r, spec.buf);
			if (!base || strcmp(base, dest)) {
				repo_err(r, NOT_IN_SERIES, dest);
				goto out;
			}
		}
		p->onto = to;
		/* the gaps on either side of it are its place */
		if (to == at || to == at - 1) {
			repo_err(r, "%.7s is there already", full);
			rc = 2;
			goto out;
		}
	}
	make_order(p);
	if (!p->s.c[p->first].nparents) {
		repo_err(r,
			 "%.7s is the first commit of the history: it "
			 "cannot be dropped or moved",
			 p->s.c[p->first].id);
		goto out;
	}
	for (i = p->first; i < p->s.n; i++) {
		if (p->s.c[i].nparents > 1) {
			repo_err(r,
				 "%.7s is a merge commit: dropping or moving "
				 "a commit needs a series without merges",
				 p->s.c[i].id);
			goto out;
		}
	}
	rc = 0;
out:
	if (rc)
		reorder_release(p);
	free(full);
	free(dest);
	free(base);
	sb_release(&spec);
	return rc;
}

void reorder_release(struct reorder *p)
{
	squash_plan_release(&p->s);
	free(p->order);
	free(p->gone);
	memset(p, 0, sizeof(*p));
}

void reorder_predict(struct repo *r, struct reorder *p)
{
	const char **picks;
	struct cmeta c;
	size_t i;
	int n;

	free(p->gone);
	p->gone = xcalloc(p->norder + 1, sizeof(*p->gone));
	p->ngone = 0;
	p->known = !p->norder;
	if (!p->norder || cmeta_read(r, p->s.c[p->first].id, &c)) {
		sb_reset(&r->err);
		return;
	}
	picks = xcalloc(p->norder, sizeof(*picks));
	for (i = 0; i < p->norder; i++)
		picks[i] = p->s.c[p->order[i]].id;
	n = c.parent ? tseq_empties(r, c.parent, picks, p->norder, p->gone) :
		       -1;
	/* unknown: the question says so, the rewrite tells */
	sb_reset(&r->err);
	if (n >= 0) {
		p->known = true;
		p->ngone = (size_t)n;
	} else {
		memset(p->gone, 0, p->norder * sizeof(*p->gone));
	}
	free(picks);
	cmeta_release(&c);
}

int commit_paths(struct repo *r, const char *id, struct argv *out)
{
	struct strbuf o = STRBUF_INIT, e = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	const char *s, *end;
	int rc = 0;

	argv_pushl(&a, "diff-tree", "-r", "-z", "--root", "--no-commit-id",
		   "--no-renames", "--name-only", id, "--", NULL);
	if (run_git(&a, NULL, &o, &e)) {
		rc = git_fail(r, "diff-tree", &e);
		goto out;
	}
	for (s = o.buf, end = o.buf + o.len; s < end; s += strlen(s) + 1)
		if (*s)
			argv_push(out, s);
out:
	argv_clear(&a);
	sb_release(&o);
	sb_release(&e);
	return rc;
}

/* The files that differ between commits a and b, into out. One git. */
static int changed_paths(struct repo *r, const char *a_id, const char *b_id,
			 struct argv *out)
{
	struct strbuf o = STRBUF_INIT, e = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	const char *s, *end;
	int rc = 0;

	argv_pushl(&a, "diff-tree", "-r", "-z", "--no-renames", "--name-only",
		   a_id, b_id, "--", NULL);
	if (run_git(&a, NULL, &o, &e)) {
		rc = git_fail(r, "diff-tree", &e);
		goto out;
	}
	for (s = o.buf, end = o.buf + o.len; s < end; s += strlen(s) + 1)
		if (*s)
			argv_push(out, s);
out:
	argv_clear(&a);
	sb_release(&o);
	sb_release(&e);
	return rc;
}

/*
 * The new series made on trees, landed. Returns 0 when done, 1 where the
 * rebase has to do it, 2 when refused (r->err says why), -1 on errors.
 */
static int reorder_fast(struct repo *r, const struct reorder *p,
			const char *onto)
{
	char *branch = fast_branch(r), *was = NULL, *now = NULL;
	struct strbuf tip = STRBUF_INIT;
	struct argv paths = ARGV_INIT;
	struct tseq_step *st = NULL;
	int rc = 1;
	size_t i;

	if (!branch)
		goto out;
	st = xcalloc(p->norder + 1, sizeof(*st));
	for (i = 0; i < p->norder; i++)
		st[i].pick = p->s.c[p->order[i]].id;
	if (p->norder) {
		rc = tseq_run(r, onto, st, p->norder, &tip);
		if (rc)
			goto out;
	} else {
		sb_adds(&tip, onto);
	}
	was = repo_tree(r, p->s.tip);
	now = repo_tree(r, tip.buf);
	rc = -1;
	if (!was || !now)
		goto drop;
	if (!p->drop) {
		if (strcmp(was, now)) {
			repo_err(r,
				 "in its new place %.7s would change what "
				 "the series ends with; nothing changed",
				 p->s.c[p->at].id);
			rc = 2;
			goto drop;
		}
		rc = tseq_finish(r, p->s.tip, tip.buf, "carve: move commit");
		goto out;
	}
	if (changed_paths(r, p->s.tip, tip.buf, &paths))
		goto drop;
	rc = move_fast_land(r, "drop", p->s.tip, tip.buf,
			    (const char *const *)paths.v, paths.n);
	if (rc == 1) {
		sb_reset(&r->err);
		repo_err(r,
			 "your changes touch the files of %.7s: commit or "
			 "stash them first; nothing changed",
			 p->s.c[p->at].id);
		rc = 2;
	}
drop:
	if (p->norder)
		tseq_drop(r);
out:
	if (rc == 1)
		sb_reset(&r->err);
	free(branch);
	free(was);
	free(now);
	free(st);
	argv_clear(&paths);
	sb_release(&tip);
	return rc;
}

/* The rewrite by a rebase with a todo of its own. Returns as reorder_run. */
static int reorder_rebase(struct repo *r, const struct reorder *p)
{
	struct strbuf todo = STRBUF_INIT, what = STRBUF_INIT;
	const char *first = p->s.c[p->first].id;
	char *tree = NULL;
	int rc = -1;
	size_t i;

	/* a drop changes files that your changes would have to go over */
	if (p->drop && !tree_is_clean(r, &what)) {
		rc = repo_err(r,
			      "dropping %.7s takes a rebase, which needs your "
			      "changes committed or stashed first (%s); "
			      "nothing changed",
			      p->s.c[p->at].id, what.buf);
		goto out;
	}
	tree = p->drop ? NULL : repo_tree(r, p->s.tip);
	if ((!p->drop && !tree) ||
	    state_str_set(r, "op", p->drop ? "drop-commit" : "move-commit") ||
	    state_str_set(r, "target", p->s.c[p->at].id) ||
	    state_str_set(r, "tip", p->s.tip) ||
	    state_str_set(r, "cached", "1") ||
	    (tree && state_str_set(r, "expect-tree", tree))) {
		state_remove(r);
		goto out;
	}
	for (i = 0; i < p->norder; i++)
		sb_addf(&todo, "pick %s\n", p->s.c[p->order[i]].id);
	if (!p->norder)
		sb_adds(&todo, "noop\n");
	rc = todo_rebase(r, first, &todo, REBASE_DROP_EMPTY,
			 p->drop ? "the drop" : "the move of the commit");
out:
	free(tree);
	sb_release(&todo);
	sb_release(&what);
	return rc;
}

/*
 * How many commits the rebase left empty and dropped. Commits that start
 * empty stay.
 */
static long left_empty(struct repo *r, const struct reorder *p,
		       const char *onto)
{
	struct strbuf range = STRBUF_INIT;
	const char *end;
	long left;
	char *n;

	sb_addf(&range, "%s..HEAD", onto);
	n = git_line(r, "rev-list", "--count", range.buf, NULL);
	if (!n || parse_long(n, &end, &left) || *end)
		left = (long)p->norder;
	free(n);
	sb_release(&range);
	return left < (long)p->norder ? (long)p->norder - left : 0;
}

/* What was done, for the result. */
static void result_of(const struct reorder *p, struct strbuf *msg)
{
	const struct squash_commit *c = &p->s.c[p->at];

	if (p->drop) {
		sb_addf(msg, "dropped %.7s \"%s\"", c->id, c->subject);
	} else if (p->onto < 0) {
		sb_addf(msg, "moved %.7s \"%s\" to the start of the series",
			c->id, c->subject);
	} else {
		sb_addf(msg, "moved %.7s \"%s\" on top of %.7s \"%s\"", c->id,
			c->subject, p->s.c[p->onto].id,
			p->s.c[p->onto].subject);
	}
}

int reorder_run(struct repo *r, struct reorder *p, struct strbuf *msg)
{
	struct strbuf spec = STRBUF_INIT;
	char *onto = NULL;
	long gone = 0;
	int rc;

	if (rebase_in_progress(r))
		return repo_err(r, REBASE_BUSY_MSG);
	if (op_in_progress(r))
		return repo_err(r, OP_BUSY_MSG);
	if (publish_refuse_from(r, p->s.c[p->first].id))
		return -1;
	sb_addf(&spec, "%s^", p->s.c[p->first].id);
	onto = repo_rev(r, spec.buf);
	sb_release(&spec);
	if (!onto)
		return repo_err(r, "no commit below %.7s", p->s.c[p->first].id);
	rc = reorder_fast(r, p, onto);
	if (rc == 1) {
		rc = reorder_rebase(r, p);
		gone = rc ? 0 : left_empty(r, p, onto);
	} else if (rc == 2) {
		rc = -1;
	}
	free(onto);
	if (!rc)
		result_of(p, msg);
	if (!rc && gone)
		sb_addf(msg, "; %ld commit%s left empty went too", gone,
			gone == 1 ? "" : "s");
	if (!rc)
		repo_status_paths(r, NULL, 0);
	return rc;
}

void reorder_describe(const struct reorder *p, struct strbuf *out)
{
	size_t i;

	for (i = p->norder; i > 0; i--) {
		const struct squash_commit *c = &p->s.c[p->order[i - 1]];

		char mark = p->order[i - 1] == p->at ? '*' : ' ';

		if (p->gone && p->gone[i - 1])
			mark = '-';
		sb_addf(out, "%c %.7s %s\n", mark, c->id, c->subject);
	}
	if (p->drop)
		sb_addf(out, "- %.7s %s\n", p->s.c[p->at].id,
			p->s.c[p->at].subject);
	/* the commit they sit on, which stays as it is */
	if (p->first > 0)
		sb_addf(out, "  %.7s %s\n", p->s.c[p->first - 1].id,
			p->s.c[p->first - 1].subject);
}

void reorder_question(const struct reorder *p, struct strbuf *q)
{
	const struct squash_commit *c = &p->s.c[p->at];
	size_t kept = p->norder - p->ngone, i;

	if (p->drop)
		sb_addf(q, "Drop %.7s \"%s\"? ", c->id, c->subject);
	else if (p->onto < 0)
		sb_addf(q, "Move %.7s \"%s\" to the start of the series? ",
			c->id, c->subject);
	else
		sb_addf(q, "Move %.7s \"%s\" on top of %.7s \"%s\"? ", c->id,
			c->subject, p->s.c[p->onto].id,
			p->s.c[p->onto].subject);
	if (!p->norder)
		sb_adds(q, "No other commit changes");
	else if (!kept)
		sb_adds(q, "No commit gets a new id");
	else if (kept == 1)
		sb_adds(q, "1 commit gets a new id");
	else
		sb_addf(q, "%zu commits get new ids", kept);
	for (i = 0; p->ngone == 1 && i < p->norder; i++)
		if (p->gone[i])
			sb_addf(q, ", %.7s \"%s\" is left empty and goes too",
				p->s.c[p->order[i]].id,
				p->s.c[p->order[i]].subject);
	if (p->ngone > 1)
		sb_addf(q, ", %zu commits left empty go too", p->ngone);
	else if (!p->known && p->drop && p->norder)
		sb_adds(q, ", a later commit may be left empty and go too");
	sb_adds(q, ", the series then:\n");
	reorder_describe(p, q);
	sb_rtrim(q);
}
