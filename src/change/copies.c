// SPDX-License-Identifier: MIT
/*
 * Where a new file was copied from, a file of HEAD with the same blob. The
 * blobs of HEAD are listed once per HEAD.
 */
#include "change/copies.h"
#include "base/catfile.h"

#include <stdlib.h>
#include <string.h>

/* A file of HEAD's tree and its blob. */
struct head_blob {
	char *oid, *path;
};

struct copy_cache {
	/* HEAD's blobs sorted by id, while HEAD is hb_tree */
	struct head_blob *hb;
	size_t nhb;
	char *hb_tree;
	/*
	 * Blobs that git did not have while HEAD's tree was nc_tree. They are
	 * no copy, even after git add has written them.
	 */
	char **nc;
	size_t nnc;
	char *nc_tree;
};

static void free_hb(struct copy_cache *c)
{
	size_t i;

	for (i = 0; i < c->nhb; i++) {
		free(c->hb[i].oid);
		free(c->hb[i].path);
	}
	free(c->hb);
	free(c->hb_tree);
	c->hb = NULL;
	c->hb_tree = NULL;
	c->nhb = 0;
}

static void copies_release(struct repo *r)
{
	struct copy_cache *c = r->copies;
	size_t i;

	if (!c)
		return;
	for (i = 0; i < c->nnc; i++)
		free(c->nc[i]);
	free(c->nc);
	free(c->nc_tree);
	free_hb(c);
	free(c);
	r->copies = NULL;
}

static struct copy_cache *copies(struct repo *r)
{
	if (!r->copies) {
		r->copies = xcalloc(1, sizeof(*r->copies));
		repo_on_release(r, copies_release);
	}
	return r->copies;
}

/* The new side's blob id in the diff's "index <old>..<new>" line. */
static char *new_blob_of(const struct fdiff *fd)
{
	size_t i;

	for (i = 0; fd && i < fd->nhdr; i++) {
		const char *h = fd->hdr[i], *dots;

		if (strncmp(h, "index ", 6) || !(dots = strstr(h, "..")))
			continue;
		dots += 2;
		return xstrndup(dots, strcspn(dots, " \n"));
	}
	return NULL;
}

static int blob_cmp(const void *a, const void *b)
{
	return strcmp(((const struct head_blob *)a)->oid,
		      ((const struct head_blob *)b)->oid);
}

/*
 * HEAD's files sorted by blob id, kept while HEAD's tree
 * stays the same. That is one git ls-tree -r per HEAD, not one per new
 * file shown.
 */
static int head_blobs(struct repo *r)
{
	char *tree = repo_rev(r, "HEAD^{tree}");
	struct copy_cache *c = copies(r);
	struct strbuf o = STRBUF_INIT;
	const char *pos, *end, *l;
	size_t len, alloc = 0;

	if (!tree)
		return -1;
	if (c->hb_tree && !strcmp(c->hb_tree, tree)) {
		free(tree);
		return 0;
	}
	free_hb(c);
	if (git_out(r, &o, GIT_PLAIN, "ls-tree", "-r", "-z", tree, NULL)) {
		free(tree);
		sb_release(&o);
		return -1;
	}
	/* "<mode> blob <id>\t<path>\0" */
	for (pos = sb_str(&o), end = pos + o.len; pos < end; pos += len + 1) {
		const char *tab, *sp;

		l = pos;
		len = strlen(l);
		tab = memchr(l, '\t', len);
		if (!tab ||
		    strncmp(strchr(l, ' ') ? strchr(l, ' ') : "", " blob ", 6))
			continue;
		sp = strchr(l, ' ') + 6;
		ALLOC_GROW(c->hb, c->nhb + 1, alloc);
		c->hb[c->nhb].oid = xstrndup(sp, (size_t)(tab - sp));
		c->hb[c->nhb++].path = xstrdup(tab + 1);
	}
	if (c->nhb)
		qsort(c->hb, c->nhb, sizeof(*c->hb), blob_cmp);
	c->hb_tree = tree;
	sb_release(&o);
	return 0;
}

/* Ids as the diffs print them, abbreviated and maybe to other lengths. */
static bool same_id(const char *a, const char *b)
{
	size_t la = strlen(a), lb = strlen(b);

	return !strncmp(a, b, la < lb ? la : lb);
}

/*
 * sha is no copy of a file in HEAD's tree. That is known from before git
 * had the blob (an untracked file shown, then staged), or remembered now
 * (add).
 */
static bool known_no_copy(struct repo *r, const char *sha, bool add)
{
	char *tree = repo_rev(r, "HEAD^{tree}");
	struct copy_cache *c = copies(r);
	size_t i;

	if (!tree)
		return false;
	if (!c->nc_tree || strcmp(c->nc_tree, tree) || c->nnc >= 256) {
		for (i = 0; i < c->nnc; i++)
			free(c->nc[i]);
		c->nnc = 0;
		free(c->nc_tree);
		c->nc_tree = tree;
	} else {
		free(tree);
	}
	for (i = 0; i < c->nnc; i++)
		if (same_id(c->nc[i], sha))
			return true;
	if (add) {
		c->nc = xrealloc(c->nc, (c->nnc + 1) * sizeof(*c->nc));
		c->nc[c->nnc++] = xstrdup(sha);
	}
	return false;
}

char *copy_source(struct repo *r, const char *path, bool cached,
		  const struct fdiff *fd)
{
	struct copy_cache *c = copies(r);
	struct strbuf spec = STRBUF_INIT;
	char *sha = new_blob_of(fd);
	size_t lo = 0, hi, k, sl;
	char *src = NULL;

	/* the diff gives the blob, abbreviated, else ask git */
	if (!sha || strspn(sha, "0") == strlen(sha)) {
		free(sha);
		if (cached) {
			sb_addf(&spec, ":%s", path);
			sha = repo_rev(r, spec.buf);
		} else {
			sha = git_line(r, "hash-object", "--", path, NULL);
		}
	}
	/*
	 * A blob git does not have, usually an untracked file's, is in no
	 * tree. HEAD's need not be listed, not even once git add has
	 * written it.
	 */
	if (!sha || known_no_copy(r, sha, false))
		goto out;
	if (repo_rev_status(r, sha)) {
		known_no_copy(r, sha, true);
		goto out;
	}
	if (head_blobs(r))
		goto out;
	/* the first id starting with sha, then all that do */
	sl = strlen(sha);
	hi = c->nhb;
	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2;

		if (strncmp(c->hb[mid].oid, sha, sl) < 0)
			lo = mid + 1;
		else
			hi = mid;
	}
	for (k = lo; k < c->nhb && !strncmp(c->hb[k].oid, sha, sl); k++) {
		/* an abbreviation another blob shares is not sure */
		if (strcmp(c->hb[k].oid, c->hb[lo].oid)) {
			free(src);
			src = NULL;
			break;
		}
		if (!src && strcmp(c->hb[k].path, path))
			src = xstrdup(c->hb[k].path);
	}
out:
	free(sha);
	sb_release(&spec);
	return src;
}
