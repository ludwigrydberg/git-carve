// SPDX-License-Identifier: MIT
/* Trees made from a tree and changes of paths in it (treebuild.h). */
#include "change/treebuild.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "base/catfile.h"
#include "base/revs.h"
#include "base/spawn.h"
#include "change/snapshot.h"

int tree_not_simple(struct repo *r, const char *path)
{
	repo_err(r, TREE_NOT_SIMPLE_MSG, path);
	return 1;
}

/* An entry of a tree object. */
struct tentry {
	char *mode, *name, *oid;
};

struct tentries {
	struct tentry *v;
	size_t n, alloc;
};

static void entries_free(struct tentries *e)
{
	size_t i;

	for (i = 0; i < e->n; i++) {
		free(e->v[i].mode);
		free(e->v[i].name);
		free(e->v[i].oid);
	}
	free(e->v);
	memset(e, 0, sizeof(*e));
}

static void entries_add(struct tentries *e, const char *mode, const char *name,
			size_t nlen, const char *oid)
{
	if (e->n == e->alloc) {
		e->alloc = e->alloc ? 2 * e->alloc : 16;
		e->v = xrealloc(e->v, e->alloc * sizeof(*e->v));
	}
	e->v[e->n].mode = xstrdup(mode);
	e->v[e->n].name = xstrndup(name, nlen);
	e->v[e->n].oid = xstrdup(oid);
	e->n++;
}

/* The entries of tree oid, from the cat-file running alongside. */
static int read_entries(struct repo *r, const char *oid, struct tentries *e)
{
	static const char hex[] = "0123456789abcdef";
	size_t raw = strlen(oid) / 2, i;
	struct strbuf obj = STRBUF_INIT;
	char type[16], hexid[65];
	const char *p, *end;
	int rc = -1;

	if (repo_cat(r, oid, &obj, type) || strcmp(type, "tree") ||
	    raw > 32) {
		repo_err(r, "cannot read tree %s", oid);
		goto out;
	}
	p = obj.buf;
	end = obj.buf + obj.len;
	while (p < end) {
		const char *sp = memchr(p, ' ', (size_t)(end - p)), *nul;
		char mode[8];

		nul = sp ? memchr(sp, '\0', (size_t)(end - sp)) : NULL;
		if (!sp || !nul || sp - p >= (long)sizeof(mode) ||
		    (size_t)(end - nul - 1) < raw) {
			repo_err(r, "tree %s is not well-formed", oid);
			goto out;
		}
		memcpy(mode, p, (size_t)(sp - p));
		mode[sp - p] = '\0';
		for (i = 0; i < raw; i++) {
			unsigned char c = (unsigned char)nul[1 + i];

			hexid[2 * i] = hex[c >> 4];
			hexid[2 * i + 1] = hex[c & 15];
		}
		hexid[2 * raw] = '\0';
		entries_add(e, mode, sp + 1, (size_t)(nul - sp - 1), hexid);
		p = nul + 1 + raw;
	}
	rc = 0;
out:
	sb_release(&obj);
	return rc;
}

static struct tentry *entry_find(struct tentries *e, const char *name,
				 size_t len)
{
	size_t i;

	for (i = 0; i < e->n; i++)
		if (strlen(e->v[i].name) == len &&
		    !memcmp(e->v[i].name, name, len))
			return &e->v[i];
	return NULL;
}

static void entry_drop(struct tentries *e, struct tentry *t)
{
	free(t->mode);
	free(t->name);
	free(t->oid);
	*t = e->v[--e->n];
}

int tree_entry_of(struct repo *r, const char *tree, const char *path,
		  char *mode, struct strbuf *oid, bool *found)
{
	struct tentries e = { 0 };
	char *cur = xstrdup(tree);
	const char *p = path;
	int rc = 0;

	*found = false;
	for (;;) {
		const char *slash = strchr(p, '/');
		size_t len = slash ? (size_t)(slash - p) : strlen(p);
		struct tentry *t;

		entries_free(&e);
		if (read_entries(r, cur, &e)) {
			rc = -1;
			break;
		}
		t = entry_find(&e, p, len);
		if (!t)
			break;
		if (slash) {
			if (strcmp(t->mode, "40000"))
				break;
			free(cur);
			cur = xstrdup(t->oid);
			p = slash + 1;
			continue;
		}
		snprintf(mode, 8, "%s", t->mode);
		sb_reset(oid);
		sb_adds(oid, t->oid);
		*found = true;
		break;
	}
	entries_free(&e);
	free(cur);
	return rc;
}

static int write_fd(int fd, const char *p, size_t n)
{
	while (n) {
		ssize_t w = write(fd, p, n);

		if (w < 0 && errno == EINTR)
			continue;
		if (w <= 0)
			return -1;
		p += w;
		n -= (size_t)w;
	}
	return 0;
}

/* The tree of entries e, made by mktree, into oid. */
static int mktree_one(struct repo *r, struct tree_builder *mk,
		      const struct tentries *e, struct strbuf *oid)
{
	struct strbuf in = STRBUF_INIT;
	int rc = 0;
	size_t i;
	char c;

	for (i = 0; i < e->n; i++) {
		const char *m = e->v[i].mode;
		const char *type = !strcmp(m, "40000")	? "tree" :
				   !strcmp(m, "160000") ? "commit" :
							  "blob";

		sb_addf(&in, "%s %s %s\t%s", m, type, e->v[i].oid,
			e->v[i].name);
		sb_addch(&in, '\0');
	}
	sb_addch(&in, '\0');
	if (write_fd(mk->in, in.buf, in.len))
		rc = repo_err(r, "git mktree went away");
	sb_reset(oid);
	while (!rc) {
		ssize_t got = read(mk->out, &c, 1);

		if (got < 0 && errno == EINTR)
			continue;
		if (got <= 0) {
			rc = repo_err(r, "git mktree went away");
			break;
		}
		if (c == '\n')
			break;
		sb_addch(oid, c);
	}
	sb_release(&in);
	return rc;
}

static int cmp_change(const void *a, const void *b)
{
	return strcmp(((const struct tree_change *)a)->path,
		      ((const struct tree_change *)b)->path);
}

/*
 * The tree of oid (NULL for none) with the changes of paths under prefix
 * (plen bytes long, sorted), into out, or out empty when nothing is left
 * in it and it is not the top.
 */
static int build(struct repo *r, struct tree_builder *mk, const char *oid,
		 struct tree_change *c, size_t n, size_t plen, struct strbuf *out)
{
	struct strbuf sub = STRBUF_INIT;
	struct tentries e = { 0 };
	size_t i = 0;
	int rc = 0;

	if (oid && read_entries(r, oid, &e)) {
		rc = -1;
		goto out;
	}
	while (i < n && !rc) {
		const char *rest = c[i].path + plen;
		const char *slash = strchr(rest, '/');
		size_t len = slash ? (size_t)(slash - rest) : strlen(rest), k;
		struct tentry *t = entry_find(&e, rest, len);

		if (!slash) {
			if (t && !strcmp(t->mode, "40000")) {
				rc = tree_not_simple(r, c[i].path);
				break;
			}
			if (t && !c[i].oid) {
				entry_drop(&e, t);
			} else if (t) {
				free(t->mode);
				free(t->oid);
				t->mode = xstrdup(c[i].mode);
				t->oid = xstrdup(c[i].oid);
			} else if (c[i].oid) {
				entries_add(&e, c[i].mode, rest, len,
					    c[i].oid);
			}
			i++;
			continue;
		}
		/* the paths in this folder, one after another as sorted */
		for (k = i + 1; k < n; k++)
			if (strncmp(c[k].path + plen, rest, len + 1))
				break;
		if (t && strcmp(t->mode, "40000")) {
			rc = tree_not_simple(r, c[i].path);
			break;
		}
		rc = build(r, mk, t ? t->oid : NULL, c + i, k - i,
			   plen + len + 1, &sub);
		if (!rc && !sub.len && t) {
			entry_drop(&e, t);
		} else if (!rc && t) {
			free(t->oid);
			t->oid = xstrdup(sub.buf);
		} else if (!rc && sub.len) {
			entries_add(&e, "40000", rest, len, sub.buf);
		}
		i = k;
	}
	sb_reset(out);
	if (!rc && (e.n || !plen))
		rc = mktree_one(r, mk, &e, out);
out:
	entries_free(&e);
	sb_release(&sub);
	return rc;
}

int tree_builder_start(struct repo *r, struct tree_builder *b)
{
	static const char *const argv[] = { "git", "mktree", "-z", "--batch",
					    NULL };

	if (spawn_pipes(argv, &b->pid, &b->in, &b->out)) {
		b->pid = 0;
		b->in = b->out = -1;
		return repo_err(r, "cannot run git mktree");
	}
	return 0;
}

void tree_builder_end(struct tree_builder *b)
{
	if (b->in >= 0)
		close(b->in);
	if (b->out >= 0)
		close(b->out);
	if (b->pid > 0)
		while (waitpid(b->pid, NULL, 0) < 0 && errno == EINTR)
			;
	b->pid = 0;
	b->in = b->out = -1;
}

int tree_build(struct repo *r, struct tree_builder *b, const char *tree,
	       struct tree_change *c, size_t n, struct strbuf *out)
{
	qsort(c, n, sizeof(*c), cmp_change);
	return build(r, b, tree, c, n, 0, out);
}

char *index_tree_from(struct repo *r, const char *tree,
		      const struct index_copy *before,
		      const struct index_copy *after)
{
	size_t hashlen = strlen(repo_empty_tree(r)) / 2, na, nb, i = 0, k = 0;
	struct tree_builder b = TREE_BUILDER_INIT;
	struct strbuf out = STRBUF_INIT;
	struct tree_change *c = NULL;
	struct ientry *va, *vb;
	char *res = NULL;
	size_t nc = 0;

	if (index_entries(before, hashlen, &vb, &nb))
		return NULL;
	if (index_entries(after, hashlen, &va, &na)) {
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
		if (!ea) {
			c[nc++].path = eb->path;
			continue;
		}
		c[nc].path = ea->path;
		snprintf(c[nc].mode, sizeof(c[nc].mode), "%s", ea->mode);
		c[nc].oid = xstrdup(ea->oid);
		nc++;
	}
	if (!nc) {
		res = xstrdup(tree);
		goto out;
	}
	if (!tree_builder_start(r, &b) &&
	    !tree_build(r, &b, tree, c, nc, &out))
		res = sb_detach(&out);
	tree_builder_end(&b);
	sb_reset(&r->err);
out:
	for (i = 0; i < nc; i++)
		free(c[i].oid);
	free(c);
	ientries_free(va, na);
	ientries_free(vb, nb);
	sb_release(&out);
	return res;
}
