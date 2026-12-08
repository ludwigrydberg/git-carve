// SPDX-License-Identifier: MIT
/*
 * The tree of an index from its tree cache (see cachetree.h). The cache
 * holds a folder as its count of entries and its tree id, or as invalid,
 * with the folders under it after it in the same order as the entries.
 */
#include "change/cachetree.h"
#include "base/revs.h"
#include "base/testpoint.h"
#include "change/treebuild.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* A folder of the tree cache. count is -1 when it is invalid. */
struct ctnode {
	const char *name;
	size_t namelen;
	long count;
	const unsigned char *oid;
	size_t first, nsub; /* its folders, in the node array */
};

struct ctree {
	struct ctnode *v;
	size_t n, alloc;
};

/* One number of a node and the character after it. */
static bool ct_number(const unsigned char **p, const unsigned char *end,
		      unsigned char after, long *v)
{
	bool neg = false, any = false;

	*v = 0;
	if (*p < end && **p == '-') {
		neg = true;
		(*p)++;
	}
	while (*p < end && **p >= '0' && **p <= '9') {
		*v = *v * 10 + (**p - '0');
		any = true;
		(*p)++;
	}
	if (!any || *p >= end || **p != after)
		return false;
	(*p)++;
	if (neg)
		*v = -*v;
	return true;
}

/*
 * The node at *p and the ones under it into t, at index at, which the
 * caller made room for. Its folders come next in the data, each with
 * those under it, and get the nsub places from t->n on.
 */
static bool ct_parse(struct ctree *t, size_t at, const unsigned char **p,
		     const unsigned char *end, size_t hashlen, int depth)
{
	const unsigned char *z = memchr(*p, 0, (size_t)(end - *p));
	struct ctnode n = { 0 };
	long nsub;
	size_t i;

	if (!z || depth > 4096)
		return false;
	n.name = (const char *)*p;
	n.namelen = (size_t)(z - *p);
	*p = z + 1;
	if (!ct_number(p, end, ' ', &n.count) ||
	    !ct_number(p, end, '\n', &nsub) || nsub < 0)
		return false;
	if (n.count >= 0) {
		if ((size_t)(end - *p) < hashlen)
			return false;
		n.oid = *p;
		*p += hashlen;
	}
	n.first = t->n;
	n.nsub = (size_t)nsub;
	ALLOC_GROW(t->v, t->n + n.nsub, t->alloc);
	t->n += n.nsub;
	t->v[at] = n;
	for (i = 0; i < n.nsub; i++)
		if (!ct_parse(t, n.first + i, p, end, hashlen, depth + 1))
			return false;
	return true;
}

/* The state of a run: the walk over the entries, the next one in it. */
struct ctrun {
	struct repo *r;
	struct tree_builder mk;
	struct iwalk w;
	int cur; /* 1 while w.e is the next entry, 0 after the last, -1 bad */
	size_t hashlen;
	const struct ctree *t;
};

static bool in_folder(const struct ientry *e, const char *prefix, size_t plen)
{
	return e->namelen > plen && !memcmp(e->name, prefix, plen);
}

static void add_line(struct strbuf *in, uint32_t mode, const char *type,
		     const unsigned char *oid, size_t hashlen, const char *name,
		     size_t nlen)
{
	size_t i;

	sb_addf(in, "%o %s ", (unsigned)mode, type);
	for (i = 0; i < hashlen; i++) {
		sb_addch(in, "0123456789abcdef"[oid[i] >> 4]);
		sb_addch(in, "0123456789abcdef"[oid[i] & 15]);
	}
	sb_addch(in, '\t');
	sb_add(in, name, nlen);
	sb_addch(in, '\0');
}

/* The folder of node (NULL for none) named name, among those of parent. */
static const struct ctnode *ct_child(const struct ctree *t,
				     const struct ctnode *parent,
				     const char *name, size_t len)
{
	size_t i;

	for (i = 0; parent && i < parent->nsub; i++) {
		const struct ctnode *c = &t->v[parent->first + i];

		if (c->namelen == len && !memcmp(c->name, name, len))
			return c;
	}
	return NULL;
}

/*
 * The tree of the entries under prefix (plen bytes, "" or ending in "/"),
 * node its folder in the cache or NULL, into oid: empty when it holds no
 * entry and is not the top. Returns -1 when it cannot be made here.
 */
static int ct_build(struct ctrun *x, const struct ctnode *node,
		    struct strbuf *prefix, struct strbuf *oid)
{
	struct strbuf in = STRBUF_INIT, sub = STRBUF_INIT;
	size_t plen = prefix->len;
	int rc = 0;

	while (!rc && x->cur > 0 && in_folder(&x->w.e, sb_str(prefix), plen)) {
		const struct ientry *e = &x->w.e;
		const char *rest = e->name + plen;
		const char *slash = memchr(rest, '/', e->namelen - plen);
		const struct ctnode *c;
		size_t len;
		long k;

		if (e->stage) {
			rc = -1;
			break;
		}
		if (!slash) {
			/* intent-to-add is in no tree */
			if (!e->ita)
				add_line(&in, e->mode,
					 (e->mode & 0170000) == 0160000 ?
						 "commit" :
						 "blob",
					 e->oid, x->hashlen, rest,
					 e->namelen - plen);
			x->cur = iwalk_next(&x->w);
			continue;
		}
		len = (size_t)(slash - rest);
		/* the name stays in prefix, as a walk of version 4 moves it */
		sb_add(prefix, rest, len + 1);
		c = ct_child(x->t, node, rest, len);
		if (c && c->count >= 0) {
			/* a valid folder: its id, and past its entries */
			for (k = 0; k < c->count; k++) {
				if (x->cur <= 0 ||
				    !in_folder(&x->w.e, sb_str(prefix),
					       prefix->len)) {
					rc = -1;
					break;
				}
				x->cur = iwalk_next(&x->w);
			}
			if (!rc)
				add_line(&in, 040000, "tree", c->oid,
					 x->hashlen, prefix->buf + plen, len);
		} else {
			rc = ct_build(x, c, prefix, &sub);
			if (!rc && sub.len) {
				sb_addf(&in, "40000 tree %s\t", sub.buf);
				sb_add(&in, prefix->buf + plen, len);
				sb_addch(&in, '\0');
			}
		}
		prefix->len = plen;
		prefix->buf[plen] = '\0';
	}
	if (x->cur < 0)
		rc = -1;
	sb_reset(oid);
	if (!rc && (in.len || !plen))
		rc = tree_builder_one(x->r, &x->mk, sb_str(&in), in.len, oid);
	sb_release(&in);
	sb_release(&sub);
	return rc;
}

/* Whether c has a conflict, which no tree holds. -1 when it cannot say. */
static int has_conflict(const struct index_copy *c, size_t hashlen)
{
	int got, rc = 0;
	struct iwalk w;

	memset(&w, 0, sizeof(w));
	if (iwalk_start(&w, c, hashlen))
		rc = -1;
	while (!rc && (got = iwalk_next(&w)) != 0)
		rc = got < 0 ? -1 : w.e.stage != 0;
	iwalk_end(&w);
	return rc;
}

/* Dies unless tree is what write-tree makes of c, for the tests. */
static void index_tree_check(struct repo *r, const struct index_copy *c,
			     const char *tree)
{
	struct strbuf path = STRBUF_INIT, env = STRBUF_INIT;
	struct strbuf want = STRBUF_INIT;
	const char *envv[2];

	sb_addf(&path, "%s.carve-check", repo_git_path(r, "index"));
	sb_addf(&env, "GIT_INDEX_FILE=%s", path.buf);
	envv[0] = env.buf;
	envv[1] = NULL;
	if (write_file(path.buf, c->data.buf, c->data.len) ||
	    git_env(r, envv, &want, "write-tree", NULL))
		die("cannot check the tree of the index");
	unlink(path.buf);
	sb_rtrim(&want);
	if (strcmp(sb_str(&want), tree))
		die(TREE_CHECK_MSG, sb_str(&want), tree);
	sb_release(&path);
	sb_release(&env);
	sb_release(&want);
}

char *index_tree_cached(struct repo *r, const struct index_copy *c)
{
	size_t hashlen = strlen(repo_empty_tree(r)) / 2, size;
	const unsigned char *p = index_ext(c, hashlen, "TREE", &size);
	struct strbuf prefix = STRBUF_INIT, oid = STRBUF_INIT;
	char hex[65], *res = NULL;
	size_t err = r->err.len;
	struct ctree t = { 0 };
	struct ctrun x;

	if (index_root_tree(c, hashlen, hex))
		return xstrdup(hex);
	/* without a cache every folder would be one more tree to make */
	if (!p || !size)
		return NULL;
	ALLOC_GROW(t.v, 1, t.alloc);
	t.n = 1;
	/* a conflict found before mktree runs, not half way through */
	if (!ct_parse(&t, 0, &p, p + size, hashlen, 0) || t.v[0].namelen ||
	    has_conflict(c, hashlen))
		goto out;
	memset(&x, 0, sizeof(x));
	x.r = r;
	x.mk = (struct tree_builder)TREE_BUILDER_INIT;
	x.hashlen = hashlen;
	if (iwalk_start(&x.w, c, hashlen))
		goto out;
	x.t = &t;
	x.cur = iwalk_next(&x.w);
	if (tree_builder_start(r, &x.mk))
		goto walked;
	/* every entry is in the tree, or the cache was not of these */
	if (!ct_build(&x, &t.v[0], &prefix, &oid) && x.cur == 0)
		res = sb_detach(&oid);
	if (res && test_flag("check-index-tree"))
		index_tree_check(r, c, res);
walked:
	tree_builder_end(&x.mk);
	iwalk_end(&x.w);
out:
	/* what mktree said is no error of the caller's command */
	sb_setlen(&r->err, err);
	free(t.v);
	sb_release(&prefix);
	sb_release(&oid);
	return res;
}

char *index_file_tree(struct repo *r, const char *before,
		      const struct index_copy *was, char **stamp)
{
	size_t hashlen = strlen(repo_empty_tree(r)) / 2, err = r->err.len;
	struct index_copy now = INDEX_COPY_INIT;
	char hex[65], *path, *tree = NULL;

	if (index_save(r, &now) || !now.exists)
		goto cached;
	if (index_root_tree(&now, hashlen, hex))
		/* a git wrote the tree with the index, nothing to make */
		tree = xstrdup(hex);
	else if (before && was && was->exists)
		tree = index_tree_from(r, before, was, &now);
	if (tree && test_flag("check-index-tree"))
		index_tree_check(r, &now, tree);
	if (tree) {
		free(*stamp);
		*stamp = index_stamp_of(now.data.buf, now.data.len);
	}
cached:
	index_copy_release(&now);
	/* the error of the command stays, whatever this one met */
	sb_setlen(&r->err, err);
	if (tree)
		return tree;
	path = repo_index_path(r);
	if (path && !read_file(path, &now.data)) {
		now.exists = true;
		tree = index_tree_cached(r, &now);
	}
	free(path);
	index_copy_release(&now);
	return tree;
}
