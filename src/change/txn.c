// SPDX-License-Identifier: MIT
/* Changes of the index on a private copy, published all or nothing. */
#include "change/txn.h"
#include "base/testpoint.h"
#include "base/spawn.h"
#include "base/revs.h"
#include "change/treebuild.h"

#define READ_COPY_MSG "cannot read the copy of the index"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

/* A new private index file next to the index, holding the copy c. */
static char *private_index(struct repo *r, const struct index_copy *c)
{
	const char *idx = repo_git_path(r, "index");
	struct strbuf path = STRBUF_INIT;
	int fd;

	if (!idx || test_flag("index-copy-fails"))
		return NULL;
	/* the pid tells git carve gc whether its owner still runs */
	sb_addf(&path, "%s.carve-%ld-XXXXXX", idx, (long)getpid());
	fd = mkstemp(path.buf);
	if (fd < 0) {
		sb_release(&path);
		return NULL;
	}
	close(fd);
	/* no index yet: git makes one where the copy would be */
	if (c->exists ? write_file(path.buf, c->data.buf, c->data.len) :
			unlink(path.buf)) {
		unlink(path.buf);
		sb_release(&path);
		return NULL;
	}
	/*
	 * The time of the index, to the second. git checks the content of a
	 * file changed in the same second as the index was written, and a
	 * copy made later would have it take that file's stat for unchanged.
	 */
	if (c->exists) {
		struct timeval tv[2] = { { c->mtime, 0 }, { c->mtime, 0 } };

		utimes(path.buf, tv);
	}
	return sb_detach(&path);
}

/* GIT_INDEX_FILE back as it was before the transaction. */
static void env_back(struct txn *t)
{
	if (t->had_env)
		setenv("GIT_INDEX_FILE", t->env, 1);
	else
		unsetenv("GIT_INDEX_FILE");
}

static void txn_end(struct txn *t)
{
	if (t->priv)
		unlink(t->priv);
	free(t->priv);
	free(t->env);
	t->priv = t->env = NULL;
	index_copy_release(&t->start);
}

/* The tree of the index GIT_INDEX_FILE points at, or NULL, with no hook. */
static char *copy_tree(struct repo *r)
{
	struct strbuf out = STRBUF_INIT, keep = STRBUF_INIT;
	char *tree = NULL;

	/* a conflict has no tree, and that is no error of the operation */
	sb_add(&keep, sb_str(&r->err), r->err.len);
	/*
	 * hooks off: a post-index-change hook must not change the copy after
	 * its tree was taken, since the copy is what gets published
	 */
	if (!git_out(r, &out, "-c", "core.hooksPath=/dev/null", "write-tree",
		     NULL) &&
	    out.len) {
		sb_rtrim(&out);
		tree = sb_detach(&out);
	}
	sb_reset(&r->err);
	sb_add(&r->err, sb_str(&keep), keep.len);
	sb_release(&keep);
	sb_release(&out);
	return tree;
}

/*
 * The tree of the copy done, made from the tree of the start copy
 * (txn_before) and the entries that differ, by one git mktree. write-tree
 * would write the whole index again for it (30 ms on a kernel tree). NULL
 * when that cannot be done (a conflict, a split or sparse index, a file
 * where a folder was), and copy_tree then.
 */
static char *built_tree(struct repo *r, const struct txn *t,
			const struct index_copy *done)
{
	size_t hashlen = strlen(repo_empty_tree(r)) / 2, na, nb, i = 0, k = 0;
	struct tree_builder b = TREE_BUILDER_INIT;
	struct strbuf out = STRBUF_INIT;
	struct tree_change *c = NULL;
	struct ientry *va, *vb;
	char *tree = NULL;
	size_t nc = 0;

	if (!r->txn_before || index_entries(&t->start, hashlen, &vb, &nb))
		return NULL;
	if (index_entries(done, hashlen, &va, &na)) {
		ientries_free(vb, nb);
		return NULL;
	}
	c = xcalloc(na + nb + 1, sizeof(*c));
	while (i < nb || k < na) {
		const struct ientry *eb = i < nb ? &vb[i] : NULL;
		const struct ientry *ea = k < na ? &va[k] : NULL;
		int cmp = !eb ? 1 : !ea ? -1 : strcmp(eb->path, ea->path);

		if ((eb && eb->stage) || (ea && ea->stage))
			goto out;
		if (cmp < 0)
			ea = NULL, i++;
		else if (cmp > 0)
			eb = NULL, k++;
		else
			i++, k++;
		/* intent-to-add is in no tree */
		if (eb && eb->ita)
			eb = NULL;
		if (ea && ea->ita)
			ea = NULL;
		if (!ea && !eb)
			continue;
		if (ea && eb && !strcmp(ea->mode, eb->mode) &&
		    !strcmp(ea->oid, eb->oid))
			continue;
		c[nc].path = ea ? ea->path : eb->path;
		if (ea) {
			snprintf(c[nc].mode, sizeof(c[nc].mode), "%s", ea->mode);
			c[nc].oid = xstrdup(ea->oid);
		}
		nc++;
	}
	if (!nc) {
		tree = xstrdup(r->txn_before);
		goto out;
	}
	if (!tree_builder_start(r, &b) &&
	    !tree_build(r, &b, r->txn_before, c, nc, &out))
		tree = sb_detach(&out);
	tree_builder_end(&b);
	sb_reset(&r->err);
out:
	for (i = 0; i < nc; i++)
		free(c[i].oid);
	free(c);
	ientries_free(va, na);
	ientries_free(vb, nb);
	sb_release(&out);
	return tree;
}

int txn_begin(struct repo *r, struct txn *t)
{
	const char *env = getenv("GIT_INDEX_FILE");

	if (index_save(r, &t->start))
		return -1;
	t->priv = private_index(r, &t->start);
	if (!t->priv) {
		txn_end(t);
		return repo_err(r, "cannot copy the index: %s",
				strerror(errno));
	}
	t->had_env = env != NULL;
	t->env = env ? xstrdup(env) : NULL;
	/* prefetched gits read the real index */
	repo_prefetch_drop(r);
	setenv("GIT_INDEX_FILE", t->priv, 1);
	/*
	 * the undo entry (txn_expect set by undo_txn_expect) starts from the
	 * tree of exactly this copy: the tree undo found for it when the copy
	 * is the index undo looked at, the root of its tree cache when that
	 * is valid, else write-tree of it
	 */
	free(r->txn_before);
	r->txn_before = NULL;
	if (r->txn_expect) {
		char *stamp = index_stamp_of(t->start.data.buf,
					     t->start.data.len);
		char hex[65];

		if (stamp && r->txn_expect_tree &&
		    !strcmp(stamp, r->txn_expect))
			r->txn_before = xstrdup(r->txn_expect_tree);
		else if (index_root_tree(&t->start,
					 strlen(repo_empty_tree(r)) / 2, hex))
			r->txn_before = xstrdup(hex);
		else
			r->txn_before = copy_tree(r);
		free(stamp);
	}
	return 0;
}

int txn_commit(struct repo *r, struct txn *t)
{
	struct index_copy done = INDEX_COPY_INIT;
	char *tree;
	int rc = 0;

	done.exists = true;
	if (read_file(t->priv, &done.data))
		rc = repo_err(r, READ_COPY_MSG);
	/* the tree of what is published, for the undo entry */
	tree = !rc && r->txn_expect ? built_tree(r, t, &done) : NULL;
	if (tree && test_flag("check-index-tree")) {
		char *want = copy_tree(r);

		if (!want || strcmp(want, tree))
			rc = repo_err(r, "the tree of the index is %s, not %s",
				      want ? want : "none", tree);
		free(want);
	}
	if (!rc && !tree && r->txn_expect) {
		/* it writes the tree cache into the copy, read again */
		tree = copy_tree(r);
		sb_reset(&done.data);
		if (read_file(t->priv, &done.data))
			rc = repo_err(r, READ_COPY_MSG);
	}
	env_back(t);
	test_point("txn:publish");
	if (!rc)
		rc = index_publish(r, &done, &t->start);
	if (!rc) {
		free(r->txn_after);
		free(r->txn_after_stamp);
		r->txn_after = tree;
		r->txn_after_stamp =
			index_stamp_of(done.data.buf, done.data.len);
		r->txn_done = true;
		tree = NULL;
		if (r->txn_keep) {
			sb_reset(&r->txn_was);
			sb_reset(&r->txn_made);
			sb_add(&r->txn_was, t->start.data.buf,
			       t->start.data.len);
			sb_add(&r->txn_made, done.data.buf, done.data.len);
			r->txn_had_index = t->start.exists;
		}
	} else {
		r->untouched = true;
	}
	free(tree);
	index_copy_release(&done);
	txn_end(t);
	return rc;
}

void txn_abort(struct repo *r, struct txn *t)
{
	env_back(t);
	r->untouched = true;
	txn_end(t);
}

/* An index entry of git ls-files -s -z: "<mode> <sha> <stage>", path. */
struct ls_entry {
	const char *meta, *path;
	size_t mlen;
};

/* The entries of out, which out keeps. */
static size_t ls_entries(const struct strbuf *out, struct ls_entry **v)
{
	const char *p = sb_str(out), *end = p + out->len;
	size_t n = 0, alloc = 0;

	*v = NULL;
	for (; p < end; p += strlen(p) + 1) {
		const char *tab = strchr(p, '\t');

		if (!tab)
			continue;
		ALLOC_GROW(*v, n + 1, alloc);
		(*v)[n++] = (struct ls_entry){ p, tab + 1, (size_t)(tab - p) };
	}
	return n;
}

/* git ls-files -s of the index copy c, or of the index for NULL. */
static int ls_index(struct repo *r, const struct index_copy *c,
		    const struct argv *paths, struct strbuf *out)
{
	const char *e[2] = { NULL, NULL };
	struct strbuf env = STRBUF_INIT;
	struct run_opts o = { 0 };
	struct argv a = ARGV_INIT;
	char *priv = NULL;
	size_t i;
	int rc;

	argv_pushl(&a, "--literal-pathspecs", "ls-files", "-s", "-z", "--",
		   NULL);
	for (i = 0; paths && i < paths->n; i++)
		argv_push(&a, paths->v[i]);
	if (!c) {
		rc = git_argv(r, &a, out, NULL);
		argv_clear(&a);
		return rc;
	}
	priv = private_index(r, c);
	if (!priv) {
		argv_clear(&a);
		return repo_err(r, "cannot copy the index");
	}
	sb_addf(&env, "GIT_INDEX_FILE=%s", priv);
	e[0] = env.buf;
	o.env = e;
	rc = run_git(&a, &o, out, NULL) ?
		     repo_err(r, "cannot list the copy of the index") :
		     0;
	unlink(priv);
	free(priv);
	sb_release(&env);
	argv_clear(&a);
	return rc;
}

static bool same_entry(const struct ls_entry *a, const struct ls_entry *b)
{
	return a->mlen == b->mlen && !memcmp(a->meta, b->meta, a->mlen);
}

/*
 * The paths of the last transaction taken back one by one: those whose
 * entry is still what it made, and the others, which another git changed,
 * stay. *kept counts those.
 */
static int revert_paths(struct repo *r, const struct index_copy *was,
			const struct index_copy *made, size_t *kept)
{
	struct strbuf lw = STRBUF_INIT, lm = STRBUF_INIT, lc = STRBUF_INIT,
		      info = STRBUF_INIT;
	struct ls_entry *vw = NULL, *vm = NULL, *vc = NULL;
	size_t nw, nm, nc = 0, i = 0, j = 0, k;
	struct argv paths = ARGV_INIT;
	int rc = -1;

	*kept = 0;
	if (ls_index(r, was, NULL, &lw) || ls_index(r, made, NULL, &lm))
		goto out;
	nw = ls_entries(&lw, &vw);
	nm = ls_entries(&lm, &vm);
	/* the paths the transaction changed, both lists sorted by path */
	while (i < nw || j < nm) {
		int c = i == nw ? 1 :
			j == nm ? -1 :
				  strcmp(vw[i].path, vm[j].path);

		if (c || !same_entry(&vw[i], &vm[j]))
			argv_push(&paths, c > 0 ? vm[j].path : vw[i].path);
		if (c <= 0)
			i++;
		if (c >= 0)
			j++;
	}
	if (!paths.n) {
		rc = 0;
		goto out;
	}
	/* the index now, on this transaction's copy (GIT_INDEX_FILE) */
	if (ls_index(r, NULL, &paths, &lc))
		goto out;
	nc = ls_entries(&lc, &vc);
	for (k = 0; k < paths.n; k++) {
		const struct ls_entry *w = NULL, *m = NULL, *c = NULL;
		const char *p = paths.v[k];
		size_t x;

		for (x = 0; x < nw && !w; x++)
			w = strcmp(vw[x].path, p) ? NULL : &vw[x];
		for (x = 0; x < nm && !m; x++)
			m = strcmp(vm[x].path, p) ? NULL : &vm[x];
		for (x = 0; x < nc && !c; x++)
			c = strcmp(vc[x].path, p) ? NULL : &vc[x];
		/* another git changed it since: it stays */
		if (!m != !c || (m && !same_entry(m, c))) {
			(*kept)++;
			continue;
		}
		if (!w && !m)
			continue;
		if (w)
			/* "<mode> <sha> <stage>" is what --index-info takes */
			sb_addf(&info, "%.*s\t%s", (int)w->mlen, w->meta, p);
		else
			sb_addf(&info, "0 %.*s\t%s",
				(int)strcspn(m->meta + strcspn(m->meta, " ") +
						     1,
					     " "),
				m->meta + strcspn(m->meta, " ") + 1, p);
		sb_addch(&info, '\0');
	}
	test_point("txn:revert");
	rc = info.len ? git_in(r, info.buf, info.len, NULL, "-c",
			       "core.hooksPath=/dev/null", "update-index", "-z",
			       "--index-info", NULL) :
			0;
out:
	free(vw);
	free(vm);
	free(vc);
	argv_clear(&paths);
	sb_release(&lw);
	sb_release(&lm);
	sb_release(&lc);
	sb_release(&info);
	return rc;
}

/*
 * revert_paths on the copy of a transaction of its own, published only
 * when nobody wrote the index meanwhile either: an entry is never
 * compared in one index and written in another.
 */
static int revert_on_copy(struct repo *r, const struct index_copy *was,
			  const struct index_copy *made, size_t *kept)
{
	struct txn t = TXN_INIT;

	if (txn_begin(r, &t))
		return -1;
	if (revert_paths(r, was, made, kept)) {
		txn_abort(r, &t);
		return -1;
	}
	return txn_commit(r, &t);
}

int txn_revert(struct repo *r)
{
	struct index_copy was = INDEX_COPY_INIT, made = INDEX_COPY_INIT;
	struct strbuf keep = STRBUF_INIT;
	size_t kept = 0;
	int rc;

	if (!r->txn_keep)
		return repo_err(r, "no transaction to take back");
	sb_add(&was.data, r->txn_was.buf, r->txn_was.len);
	was.exists = r->txn_had_index;
	sb_add(&made.data, r->txn_made.buf, r->txn_made.len);
	made.exists = true;
	/* the transactions below are no ones to keep */
	repo_txn_unkeep(r);
	sb_add(&keep, sb_str(&r->err), r->err.len);
	rc = index_publish(r, &was, &made);
	if (rc) {
		/* another git wrote the index since: path by path */
		sb_reset(&r->err);
		sb_add(&r->err, sb_str(&keep), keep.len);
		int tries;

		/* another git again meanwhile: once more from what it left */
		for (tries = 0; tries < 3; tries++) {
			sb_reset(&r->err);
			rc = revert_on_copy(r, &was, &made, &kept);
			if (!rc)
				break;
		}
		if (!rc && kept)
			repo_warn(r,
				  "warning: %zu path%s that another git "
				  "changed meanwhile stay%s as that git left "
				  "it\n",
				  kept, kept == 1 ? "" : "s",
				  kept == 1 ? "s" : "");
	}
	sb_release(&keep);
	index_copy_release(&was);
	index_copy_release(&made);
	return rc;
}

char *txn_made_tree(struct repo *r)
{
	struct index_copy made = INDEX_COPY_INIT;
	const char *e[2] = { NULL, NULL };
	struct strbuf env = STRBUF_INIT;
	struct strbuf out = STRBUF_INIT;
	struct run_opts o = { 0 };
	struct argv a = ARGV_INIT;
	char *priv, *tree = NULL;

	const struct strbuf *bound = repo_index_bound(r);

	if (!bound)
		return NULL;
	sb_add(&made.data, bound->buf, bound->len);
	made.exists = true;
	priv = private_index(r, &made);
	index_copy_release(&made);
	if (!priv)
		return NULL;
	sb_addf(&env, "GIT_INDEX_FILE=%s", priv);
	e[0] = env.buf;
	o.env = e;
	argv_pushl(&a, "-c", "core.hooksPath=/dev/null", "write-tree", NULL);
	if (!run_git(&a, &o, &out, NULL) && out.len) {
		sb_rtrim(&out);
		tree = sb_detach(&out);
	}
	unlink(priv);
	free(priv);
	argv_clear(&a);
	sb_release(&env);
	sb_release(&out);
	return tree;
}

int txn_begin_bound(struct repo *r, struct txn *t)
{
	const struct strbuf *bound = repo_index_bound(r);
	const char *env = getenv("GIT_INDEX_FILE");

	if (!bound)
		return 1;
	if (test_flag("bound-copy-fails"))
		return repo_err(r, "cannot copy the index");
	t->start.exists = true;
	sb_add(&t->start.data, bound->buf, bound->len);
	t->priv = private_index(r, &t->start);
	if (!t->priv) {
		txn_end(t);
		return repo_err(r, "cannot copy the index");
	}
	t->had_env = env != NULL;
	t->env = env ? xstrdup(env) : NULL;
	repo_prefetch_drop(r);
	setenv("GIT_INDEX_FILE", t->priv, 1);
	return 0;
}

char *txn_start_tree(struct repo *r, const struct txn *t)
{
	char hex[65];

	if (index_root_tree(&t->start, strlen(repo_empty_tree(r)) / 2, hex))
		return xstrdup(hex);
	return copy_tree(r);
}
