// SPDX-License-Identifier: MIT
/*
 * The hunks of a patch applied without their context, as git apply -C0
 * does when a later commit changed the lines around them: only a place
 * that is the one place of its lines gives a tree that can be trusted.
 */
#include "read/linesonce.h"
#include "base/catfile.h"
#include "base/spawn.h"
#include "read/diff.h"

#include <stdlib.h>
#include <string.h>

struct blobs {
	struct strbuf *data;
	bool *found;
};

static bool keep_blob(void *ctx, size_t i, const char *data, size_t len)
{
	struct blobs *b = ctx;

	if (data) {
		sb_add(&b->data[i], data, len);
		b->found[i] = true;
	}
	return true;
}

/* Whether line l of a hunk is on the side the patch is applied to. */
static bool on_side(const struct dline *l, bool reverse)
{
	return l->op == ' ' || l->op == (reverse ? '+' : '-');
}

/* Whether the side's lines of h from first to last start at p in end. */
static bool block_at(const struct hunk *h, size_t first, size_t last,
		     bool reverse, const char *p, const char *end)
{
	size_t i;

	for (i = first; i <= last; i++) {
		const struct dline *l = &h->lines[i];
		const char *nl;

		if (!on_side(l, reverse))
			continue;
		if (p >= end)
			return false;
		nl = memchr(p, '\n', end - p);
		if (!nl)
			nl = end;
		if ((size_t)(nl - p) != l->len || memcmp(p, l->text, l->len))
			return false;
		p = nl + (nl < end);
	}
	return true;
}

/* Whether the lines of hunk h to match occur exactly once in blob. */
static bool hunk_once(const struct hunk *h, bool reverse,
		      const struct strbuf *blob)
{
	const char *p = sb_str(blob), *end = p + blob->len;
	size_t first = 0, last = 0, i, n = 0;
	bool changes = false, any = false;

	for (i = 0; i < h->nlines; i++) {
		if (h->lines[i].op == ' ')
			continue;
		if (!changes)
			first = i;
		last = i;
		changes = true;
	}
	for (i = first; changes && i <= last; i++)
		any |= on_side(&h->lines[i], reverse);
	/* a hunk that only adds has nothing to match: its place is a guess */
	if (!any)
		return false;
	/* at every line, so that occurrences that overlap count each */
	while (p < end || (p == end && !blob->len)) {
		const char *nl = memchr(p, '\n', end - p);

		if (block_at(h, first, last, reverse, p, end) && ++n > 1)
			return false;
		if (!nl)
			break;
		p = nl + 1;
	}
	return n == 1;
}

/*
 * Whether git apply -C0 can place every hunk of patch in the files of rev
 * in only one way: the lines it matches, from the first change of a hunk
 * to its last (the old side, or the new one when reverse), occur exactly
 * once in that file, and once in the file the patch was made from. Once
 * in rev alone is not enough: a later commit may have taken away the
 * occurrence the patch meant and left another. A hunk with nothing to
 * match, a file new or gone, a binary one or one without an index line is
 * never sure. Returns 1 when sure, 0 when not and -1 when git failed,
 * with the error in r->err.
 */
static int patch_lines_once(struct repo *r, const char *rev, const char *patch,
			    size_t len, bool reverse)
{
	struct strbuf err = STRBUF_INIT, *names;
	struct blobs b = { NULL, NULL };
	struct fdiff *fd = NULL;
	size_t n = 0, i, j;
	char **oids;
	int rc = 0;

	if (diff_parse(patch, len, &fd, &n, &err)) {
		sb_release(&err);
		return 0;
	}
	sb_release(&err);
	/* the file in rev at i, the one the patch was made from at n + i */
	names = xcalloc(2 * n + 1, sizeof(*names));
	oids = xcalloc(2 * n + 1, sizeof(*oids));
	b.data = xcalloc(2 * n + 1, sizeof(*b.data));
	b.found = xcalloc(2 * n + 1, sizeof(*b.found));
	for (i = 0; i < n; i++) {
		const char *path = reverse ? fd[i].new_path : fd[i].old_path;
		char *src = fdiff_blob(&fd[i], reverse);

		if (src)
			sb_adds(&names[n + i], src);
		free(src);
		if (!path || !src || fd[i].binary || fd[i].is_new ||
		    fd[i].is_deleted || !fd[i].nhunks)
			goto out;
		sb_addf(&names[i], "%s:%s", rev, path);
		oids[i] = names[i].buf;
		oids[n + i] = names[n + i].buf;
	}
	if (repo_cat_each(r, oids, 2 * n, keep_blob, &b)) {
		rc = repo_err(r, "git cat-file went away");
		goto out;
	}
	for (i = 0; i < n; i++) {
		if (!b.found[i] || !b.found[n + i])
			goto out;
		for (j = 0; j < fd[i].nhunks; j++)
			if (!hunk_once(&fd[i].hunks[j], reverse, &b.data[i]) ||
			    !hunk_once(&fd[i].hunks[j], reverse,
				       &b.data[n + i]))
				goto out;
	}
	rc = 1;
out:
	for (i = 0; i < 2 * n; i++) {
		sb_release(&names[i]);
		sb_release(&b.data[i]);
	}
	free(names);
	free(oids);
	free(b.data);
	free(b.found);
	fdiff_free_array(fd, n);
	return rc;
}

int apply_lines(struct repo *r, const char *const *env, const char *rev,
		const struct strbuf *patch, bool reverse)
{
	struct run_opts o = { .env = env,
			      .in = patch->buf,
			      .inlen = patch->len };
	struct strbuf e = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	int ctx, rc = -1;

	for (ctx = 0; ctx < 2 && rc; ctx++) {
		/* -C0 only where its place is sure, else a guess */
		if (ctx && patch_lines_once(r, rev, patch->buf, patch->len,
					    reverse) != 1)
			break;
		argv_clear(&a);
		argv_pushl(&a, "apply", "--cached", NULL);
		if (reverse)
			argv_push(&a, "--reverse");
		if (ctx)
			argv_push(&a, "-C0");
		argv_pushl(&a, "--whitespace=nowarn", "-", NULL);
		rc = run_git(&a, &o, NULL, &e) ? -1 : 0;
	}
	argv_clear(&a);
	sb_release(&e);
	return rc;
}
