// SPDX-License-Identifier: MIT
/*
 * absorb, moving unstaged change blocks into the commits that own their
 * lines (ops/blame.c finds them). Planning and applying share the blame
 * of each block and stay together.
 */
#include "ops/absorb.h"
#include "change/txn.h"
#include "base/testpoint.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The commits absorb listed for key, "<range> <HEAD>". */
struct absorb_cache {
	char *key;
	struct strbuf list;
};

static void ab_cache_release(struct repo *r)
{
	struct absorb_cache *c = r->absorb;

	if (!c)
		return;
	free(c->key);
	sb_release(&c->list);
	free(c);
	r->absorb = NULL;
}

static struct absorb_cache *ab_cache(struct repo *r)
{
	if (!r->absorb) {
		r->absorb = xcalloc(1, sizeof(*r->absorb));
		repo_on_release(r, ab_cache_release);
	}
	return r->absorb;
}

#include "read/diff.h"
#include "change/patch.h"
#include "ops/series.h"
#include "ops/split.h"
#include "shared/opstate.h"
#include "read/status.h"
#include "shared/rebase.h"
#include "shared/cdiff.h"
#include "base/spawn.h"
#include "base/config.h"
#include "base/catfile.h"
#include "ops/fixup.h"
#include "read/diffload.h"
#include "read/diffscan.h"
#include "read/selection.h"
#include "ops/absorbmatch.h"
#include "ops/blame.h"

void absorb_plan_free(struct absorb_hunk *v, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++) {
		free(v[i].path);
		free(v[i].spec);
		free(v[i].target);
		free(v[i].why);
		free(v[i].body);
	}
	free(v);
}

/*
 * The commits of range, or of the series (series_revs) for NULL, newest
 * first, one full id per line.
 */
static int range_commits(struct repo *r, const char *range, struct strbuf *out)
{
	struct strbuf key = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	char *head, *name = NULL;
	int rc = 0;
	size_t i;

	argv_pushl(&a, "rev-list", "--no-merges", NULL);
	if (range)
		argv_push(&a, range);
	else
		series_revs(r, &a, &name);
	argv_push(&a, "--");
	/* the plan's list again for its apply, while HEAD is the same */
	head = repo_rev(r, "HEAD");
	for (i = 0; i < a.n; i++)
		sb_addf(&key, "%s ", a.v[i]);
	sb_adds(&key, head ? head : "-");
	if (ab_cache(r)->key && !strcmp(ab_cache(r)->key, key.buf)) {
		sb_add(out, sb_str(&ab_cache(r)->list), ab_cache(r)->list.len);
		goto out;
	}
	if (run_git(&a, NULL, out, NULL)) {
		rc = repo_err(r, "cannot list the commits of %s",
			      range ? range : "the series");
		goto out;
	}
	if (!out->len) {
		rc = range ? repo_err(r, "no commits in %s", range) :
			     repo_err(r, "no commits above %s",
				      name && strcmp(name, "published") ?
					      name :
					      "what is published");
		goto out;
	}
	free(ab_cache(r)->key);
	ab_cache(r)->key = sb_detach(&key);
	sb_reset(&ab_cache(r)->list);
	sb_add(&ab_cache(r)->list, out->buf, out->len);
out:
	free(head);
	free(name);
	argv_clear(&a);
	sb_release(&key);
	return rc;
}

static bool in_commits(const struct strbuf *commits, const char *id)
{
	const char *p = sb_str(commits);
	size_t len = strlen(id);

	for (; (p = strstr(p, id)); p += len)
		if ((p == commits->buf || p[-1] == '\n') &&
		    (p[len] == '\n' || !p[len]))
			return true;
	return false;
}

/* Number of lines of path in HEAD (through the cat-file worker). */
static int head_lines(struct repo *r, const char *path)
{
	struct strbuf spec = STRBUF_INIT, out = STRBUF_INIT;
	int n = 0;

	sb_addf(&spec, "HEAD:%s", path);
	if (!repo_cat(r, spec.buf, &out, NULL)) {
		n = (int)count_lines(out.buf, out.len);
		if (out.len && out.buf[out.len - 1] != '\n')
			n++;
	}
	sb_release(&spec);
	sb_release(&out);
	return n;
}

/* The lines of HEAD a -U0 hunk is blamed from, or why there are none. */
static void hunk_range(const struct hunk *h, int nlines, struct blame_range *br,
		       struct strbuf *why)
{
	if (h->old_count) {
		/* the removed lines themselves */
		br->a = h->old_start;
		br->b = h->old_start + h->old_count - 1;
		return;
	}
	/* for an insertion, the lines around it */
	br->a = h->old_start > 0 ? h->old_start : 1;
	br->b = h->old_start + 1 <= nlines ? h->old_start + 1 : br->a;
	if (br->a > nlines) {
		br->a = br->b = 0;
		sb_adds(why, "no lines around it to blame");
	}
}

/* The target from the commits blamed for a hunk, or why it has none. */
static void hunk_target(const struct blame_range *br,
			const struct strbuf *commits, struct absorb_hunk *ah,
			struct strbuf *why)
{
	char id[41];

	if (!br->a)
		return;
	if (br->n != 1) {
		sb_addf(why, "its lines come from %d commits", br->n);
		return;
	}

	snprintf(id, sizeof(id), "%.40s", sb_str(&br->ids));
	if (!in_commits(commits, id)) {
		sb_addf(why, "its lines come from %.7s, outside the series",
			id);
		return;
	}
	ah->target = xstrdup(id);
}

/* Plan the hunks of one file, with one blame for all of them. */
static void plan_file(struct repo *r, const struct fdiff *fd, const char *path,
		      const struct strbuf *commits, struct absorb_hunk **v,
		      size_t *n, size_t *alloc)
{
	struct blame_range *br = xcalloc(fd->nhunks + 1, sizeof(*br));
	struct strbuf *why = xcalloc(fd->nhunks + 1, sizeof(*why));
	int nlines = head_lines(r, path);
	bool failed;
	size_t h;

	for (h = 0; h < fd->nhunks; h++)
		hunk_range(&fd->hunks[h], nlines, &br[h], &why[h]);
	failed = blame_file(r, path, br, fd->nhunks, false, NULL, NULL) != 0;
	for (h = 0; h < fd->nhunks; h++) {
		const struct hunk *hk = &fd->hunks[h];
		struct absorb_hunk *ah;

		ALLOC_GROW(*v, *n + 1, *alloc);
		ah = &(*v)[(*n)++];
		memset(ah, 0, sizeof(*ah));
		ah->path = xstrdup(path);
		ah->line = hk->new_count ? hk->new_start : hk->old_start;
		ah->new_start = hk->new_start;
		ah->new_count = hk->new_count;
		ah->spec = absorb_hunk_spec(hk);
		ah->body = absorb_hunk_body(hk);
		if (failed && br[h].a)
			sb_adds(&why[h], "git blame failed");
		else
			hunk_target(&br[h], commits, ah, &why[h]);
		if (why[h].len)
			ah->why = sb_detach(&why[h]);
		sb_release(&br[h].ids);
		sb_release(&why[h]);
	}
	free(br);
	free(why);
}

int absorb_plan(struct repo *r, const char *range, struct absorb_hunk **out,
		size_t *nout)
{
	struct diff_opts zero = { .context = 0 };
	struct strbuf commits = STRBUF_INIT;
	size_t n = 0, alloc = 0, nf = 0, f;
	struct absorb_hunk *v = NULL;
	struct fdiff *fds = NULL;
	int rc = -1;

	*out = NULL;
	*nout = 0;
	if (have_staged(r)) {
		repo_err(r, "the index has staged changes: absorb works on "
			    "unstaged ones; commit or unstage first");
		goto out;
	}
	if (range_commits(r, range, &commits) ||
	    load_diff_all(r, false, &zero, &fds, &nf))
		goto out;
	for (f = 0; f < nf; f++) {
		const struct fdiff *fd = &fds[f];
		const char *path;

		path = fd->new_path ? fd->new_path : fd->old_path;

		if (!path)
			continue;
		if (!fdiff_line_ops(fd, NULL) || fd->is_new) {
			ALLOC_GROW(v, n + 1, alloc);
			memset(&v[n], 0, sizeof(v[n]));
			v[n].path = xstrdup(path);
			v[n].why = xstrdup("a whole-file change");
			n++;
			continue;
		}
		plan_file(r, fd, path, &commits, &v, &n, &alloc);
	}
	*out = v;
	*nout = n;
	v = NULL;
	n = 0;
	rc = 0;
out:
	absorb_plan_free(v, n);
	fdiff_free_array(fds, nf);
	sb_release(&commits);
	return rc;
}

void absorb_describe(struct repo *r, const struct absorb_hunk *v, size_t n,
		     struct strbuf *out)
{
	struct strbuf names = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	size_t i;

	/* "<full> <short> <subject>" of every target, in one git log */
	argv_pushl(&a, "log", "--no-walk=unsorted", "--no-color",
		   "--format=%H %h %s", NULL);
	for (i = 0; i < n; i++)
		if (v[i].target)
			argv_push(&a, v[i].target);
	if (a.n > 4)
		run_git(&a, NULL, &names, NULL);
	argv_clear(&a);
	for (i = 0; i < n; i++) {
		if (v[i].target) {
			const char *p = strstr(sb_str(&names), v[i].target);
			const char *s;

			s = p ? p + strlen(v[i].target) + 1 : NULL;

			if (s)
				sb_addf(out, "%s:%d -> %.*s\n", v[i].path,
					v[i].line, (int)strcspn(s, "\n"), s);
			else
				sb_addf(out, "%s:%d -> %s\n", v[i].path,
					v[i].line, v[i].target);
		} else {
			sb_addf(out, "%s%s%.0d stays: %s\n", v[i].path,
				v[i].line ? ":" : "", v[i].line, v[i].why);
		}
	}
	sb_release(&names);
}

/*
 * Stage the hunks of the targets given (ended by NULL) as fds has them,
 * with one patch for all files and one git apply. fds are diffs of the
 * work tree as it is, and no file is diffed again.
 */
static int stage_targets(struct repo *r, const struct absorb_hunk *v, size_t n,
			 const char *const *targets, const struct fdiff *fds,
			 size_t nf, int *count)
{
	struct strbuf patch = STRBUF_INIT, err = STRBUF_INIT;
	size_t f, t;
	int rc = 0;

	for (f = 0; !rc && f < nf; f++) {
		struct strbuf spec = STRBUF_INIT;
		struct fdiff fd;

		for (t = 0; targets[t]; t++)
			absorb_target_spec(v, n, targets[t], &fds[f], &spec,
					   count);
		if (spec.len) {
			fdiff_dup(&fds[f], &fd);
			if (sel_apply(&fd, spec.buf, &err) < 0 ||
			    build_patch(&fd, PATCH_STAGE, &patch, &err) < 0)
				rc = repo_err(r, "%s", err.buf);
			fdiff_free(&fd);
		}
		sb_release(&spec);
	}
	/* fds are -U0 diffs (load_diff_all with zero context) */
	if (!rc && patch.len)
		rc = apply_patch_zero(r, &patch, false, true);
	sb_release(&patch);
	sb_release(&err);
	return rc ? -1 : 0;
}

/*
 * The blocks of which staged, in a transaction (change/txn.h) that stays
 * known, so that a fixup that fails takes back exactly this staging
 * (txn_revert). Refused when another git staged something meanwhile,
 * which would else go into the commits with the blocks.
 */
static int stage_owned(struct repo *r, const struct absorb_hunk *v, size_t n,
		       const char **which, struct fdiff *fds, size_t nf,
		       int *count)
{
	struct txn t = TXN_INIT;

	r->txn_keep = true;
	if (txn_begin(r, &t))
		return -1;
	test_point("absorb:stage");
	if (have_staged(r)) {
		txn_abort(r, &t);
		return repo_err(r, INDEX_CHANGED_MSG);
	}
	if (stage_targets(r, v, n, which, fds, nf, count)) {
		txn_abort(r, &t);
		return -1;
	}
	return txn_commit(r, &t);
}

/*
 * The tree that target with its blocks makes (*tree, NULL when they do
 * not apply to it), worked out on a copy of the index that is thrown
 * away: the index is never touched.
 */
static int blocks_tree(struct repo *r, const struct absorb_hunk *v, size_t n,
		       const char *target, struct fdiff *fds, size_t nf,
		       char **tree)
{
	const char *one[2] = { target, NULL };
	bool untouched = r->untouched;
	struct txn t = TXN_INIT;
	int c = 0, rc;

	*tree = NULL;
	if (txn_begin(r, &t))
		return -1;
	rc = stage_targets(r, v, n, one, fds, nf, &c);
	if (!rc)
		*tree = change_tree_onto(r, target);
	txn_abort(r, &t);
	/* throwing the copy away is no failure of the operation */
	r->untouched = untouched;
	return rc;
}

/*
 * All targets in one rebase. Each target's tree is made with its blocks,
 * staged alone and then unstaged again, and then everything is staged for
 * fixup_trees. Returns -2 when a block does not apply to its target
 * directly, and the caller then goes one target at a time. Else returns as
 * fixup_trees.
 */
static int apply_at_once(struct repo *r, const struct absorb_hunk *v, size_t n,
			 char **targets, size_t nt, int *moved)
{
	char **trees = xcalloc(nt + 1, sizeof(*trees));
	struct diff_opts zero = { .context = 0 };
	struct fdiff *fds = NULL;
	int rc = -1, count = 0;
	const char **all;
	size_t nf = 0, t;

	all = xcalloc(nt + 1, sizeof(*all));

	if (load_diff_all(r, false, &zero, &fds, &nf) ||
	    absorb_plan_holds(r, v, n, targets, nt, fds, nf))
		goto out;
	for (t = 0; t < nt; t++) {
		all[t] = targets[t];
		if (blocks_tree(r, v, n, targets[t], fds, nf, &trees[t]))
			goto out;
		if (!trees[t]) {
			rc = -2;
			goto out;
		}
	}
	if (stage_owned(r, v, n, all, fds, nf, &count))
		goto out;
	rc = fixup_trees(r, targets, trees, nt, true);
	if (rc >= 0)
		*moved += count;
out:
	repo_txn_unkeep(r);
	for (t = 0; t < nt; t++)
		free(trees[t]);
	free(trees);
	free(all);
	fdiff_free_array(fds, nf);
	return rc;
}

int absorb_apply_plan(struct repo *r, const char *range,
		      const struct absorb_hunk *plan, size_t n, int *moved)
{
	struct absorb_hunk *v = xcalloc(n + 1, sizeof(*v));
	struct diff_opts zero = { .context = 0 };
	struct strbuf commits = STRBUF_INIT;
	const char *pos, *end, *l;
	char **targets = NULL;
	size_t i, j, nt = 0;
	size_t len;
	int rc = 0;

	*moved = 0;
	/* our copy, where the targets are crossed out as they are done */
	for (i = 0; i < n; i++) {
		v[i] = plan[i];
		v[i].path = xstrdup(plan[i].path);
		v[i].spec = plan[i].spec ? xstrdup(plan[i].spec) : NULL;
		v[i].target = plan[i].target ? xstrdup(plan[i].target) : NULL;
		v[i].why = plan[i].why ? xstrdup(plan[i].why) : NULL;
		v[i].body = plan[i].body ? xstrdup(plan[i].body) : NULL;
	}
	/*
	 * The targets oldest first (the commits come newest first), all
	 * moved in one rebase when every block applies to its target as it
	 * is there
	 */
	if (range_commits(r, range, &commits))
		rc = -1;
	targets = xcalloc(n + 1, sizeof(*targets));
	pos = sb_str(&commits);
	end = pos + commits.len;
	while (!rc && (l = next_line(&pos, end, &len))) {
		for (i = 0; i < n; i++)
			if (v[i].target && strlen(v[i].target) == len &&
			    !strncmp(v[i].target, l, len))
				break;
		if (i < n) {
			memmove(targets + 1, targets, nt * sizeof(*targets));
			targets[0] = v[i].target;
			nt++;
		}
	}
	if (!rc && nt) {
		rc = apply_at_once(r, v, n, targets, nt, moved);
		if (rc != -2)
			nt = 0; /* done, or failed */
		else
			rc = 0;
	}
	/*
	 * one target at a time, newest first, since a rewrite leaves the
	 * older ones as they are
	 */
	for (j = nt; !rc && j > 0; j--) {
		const char *one[2] = { targets[j - 1], NULL };
		struct fdiff *fds = NULL;
		size_t nf = 0;
		int count = 0;

		if (load_diff_all(r, false, &zero, &fds, &nf)) {
			rc = -1;
			break;
		}
		rc = stage_owned(r, v, n, one, fds, nf, &count);
		fdiff_free_array(fds, nf);
		if (!rc && count) {
			rc = fixup_to(r, one[0], true);
			if (rc >= 0)
				*moved += count;
		}
		repo_txn_unkeep(r);
		if (rc < 0)
			break;
	}
	free(targets);
	absorb_plan_free(v, n);
	sb_release(&commits);
	return rc;
}
