// SPDX-License-Identifier: MIT
/*
 * The commits that last touched lines of HEAD, from git blame: for
 * absorb's targets, and for the commit pickers of f and t.
 */
#include "ops/blame.h"
#include "read/diff.h"
#include "base/spawn.h"
#include "base/config.h"
#include "shared/publish.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* Add id to r's commits unless it is there already. */
static void add_commit(struct blame_range *br, const char *id)
{
	const char *p = sb_str(&br->ids);

	for (; (p = strstr(p, id)); p++)
		if ((p == br->ids.buf || p[-1] == '\n') && p[40] == '\n')
			return;
	sb_addf(&br->ids, "%s\n", id);
	br->n++;
}

/* One more line of commit id. */
static void count_commit(struct blame_count **v, size_t *n, size_t *alloc,
			 const char *id)
{
	size_t i;

	for (i = 0; i < *n; i++)
		if (!strcmp((*v)[i].id, id)) {
			(*v)[i].n++;
			return;
		}
	ALLOC_GROW(*v, *n + 1, *alloc);
	(*v)[*n].id = xstrdup(id);
	(*v)[(*n)++].n = 1;
}

/*
 * The commits of git blame --porcelain output out that are boundaries, in
 * bnd. "boundary" follows the first header of such a commit only.
 */
static void boundaries(const struct strbuf *out, struct argv *bnd)
{
	const char *pos = sb_str(out), *end = pos + out->len, *l;
	char id[41] = "";
	size_t len;

	while ((l = next_line(&pos, end, &len))) {
		/* a header is "<40 hex> <orig> <final> ..." */
		if (len > 40 && l[40] == ' ' &&
		    strspn(l, "0123456789abcdef") == 40) {
			memcpy(id, l, 40);
			id[40] = '\0';
		} else if (len == 8 && !memcmp(l, "boundary", 8) && *id) {
			argv_push(bnd, id);
		}
	}
}

int blame_file(struct repo *r, const char *path, struct blame_range *v,
	       size_t n, bool series, struct blame_count **cnt, size_t *ncnt)
{
	struct argv a = ARGV_INIT, bnd = ARGV_INIT;
	struct strbuf out = STRBUF_INIT;
	const char *pos, *end, *l;
	size_t len, i, any = 0;
	size_t calloc_ = 0;
	int rc;

	argv_pushl(&a, "blame", "-M", "--porcelain", NULL);
	if (repo_config_bool(r, "carve.absorbCopies", false))
		argv_push(&a, "-C");
	for (i = 0; i < n; i++) {
		char lr[64];

		if (!v[i].a)
			continue;
		snprintf(lr, sizeof(lr), "%d,%d", v[i].a, v[i].b);
		argv_pushl(&a, "-L", lr, NULL);
		any++;
	}
	if (!any) {
		argv_clear(&a);
		return 0;
	}
	argv_push(&a, "HEAD");
	if (series) {
		argv_push(&a, "--not");
		publish_args(r, &a);
	}
	argv_pushl(&a, "--", path, NULL);
	rc = run_git(&a, NULL, &out, NULL);
	argv_clear(&a);
	if (series && !rc)
		boundaries(&out, &bnd);
	pos = sb_str(&out);
	end = pos + out.len;
	while (!rc && (l = next_line(&pos, end, &len))) {
		const char *num;
		int final = 0;
		char id[41];
		long orig;
		size_t k;

		/* "<40 hex> <orig> <final> [<count>]": a line's header */
		if (len < 41 || l[40] != ' ')
			continue;
		for (k = 0; k < 40; k++)
			if (!strchr("0123456789abcdef", l[k]))
				break;
		/* the orig number, then the final one */
		num = l + 41;
		if (k < 40 || parse_long(num, &num, &orig) || num[0] != ' ' ||
		    parse_int(num + 1, NULL, &final))
			continue;
		memcpy(id, l, 40);
		id[40] = '\0';
		/* a line of published history, from its first commit or older */
		for (k = 0; k < bnd.n; k++)
			if (!strcmp(bnd.v[k], id))
				snprintf(id, sizeof(id), "%s", BLAME_PUBLISHED);
		for (i = 0; i < n; i++)
			if (v[i].a && final >= v[i].a && final <= v[i].b)
				add_commit(&v[i], id);
		if (cnt && ncnt)
			count_commit(cnt, ncnt, &calloc_, id);
	}
	sb_release(&out);
	argv_clear(&bnd);
	return rc ? -1 : 0;
}

void blame_counts_free(struct blame_count *v, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		free(v[i].id);
	free(v);
}

static int by_lines(const void *a, const void *b)
{
	const struct blame_count *x = a, *y = b;

	if (x->n != y->n)
		return (x->n < y->n) - (x->n > y->n);
	return strcmp(x->id, y->id);
}

int blame_change(struct repo *r, const struct fdiff *fd, bool series,
		 struct blame_count **out, size_t *nout, int *nlines)
{
	bool *rm = NULL, *near = NULL, *use, any_sel = false;
	struct blame_range *br = NULL;
	size_t nbr = 0, abr = 0, h, j;
	int total, l, rc = -1;

	*out = NULL;
	*nout = 0;
	*nlines = 0;
	if (!fd->old_path || fd->is_new)
		return repo_err(r, "a new file: no lines of it in HEAD");
	if (fd->binary || fd->combined || !fd->nhunks)
		return repo_err(r, "no changed lines to blame");
	/* the last old line the diff names, without reading the file */
	for (h = 0, total = 0; h < fd->nhunks; h++)
		if (fd->hunks[h].old_start + fd->hunks[h].old_count > total)
			total = fd->hunks[h].old_start + fd->hunks[h].old_count;
	rm = xcalloc((size_t)total + 2, sizeof(*rm));
	near = xcalloc((size_t)total + 2, sizeof(*near));
	for (h = 0; h < fd->nhunks; h++)
		for (j = 0; j < fd->hunks[h].nlines; j++)
			if (fd->hunks[h].lines[j].sel &&
			    fd->hunks[h].lines[j].op != ' ')
				any_sel = true;
	for (h = 0; h < fd->nhunks; h++) {
		const struct hunk *hk = &fd->hunks[h];
		size_t k, e;
		/* the old line a block of changes comes after */
		int last;

		last = hk->old_count ? hk->old_start - 1 : hk->old_start;

		for (j = 0; j < hk->nlines; j = e) {
			bool has_rm = false, take_add = false;

			if (hk->lines[j].op == ' ') {
				last = hk->lines[j].old_no;
				e = j + 1;
				continue;
			}
			/* a block of changed lines, j..e */
			for (e = j; e < hk->nlines && hk->lines[e].op != ' ';
			     e++)
				if (hk->lines[e].op == '-')
					has_rm = true;
			for (k = j; k < e; k++) {
				const struct dline *d = &hk->lines[k];

				if (!d->sel && any_sel)
					continue;
				if (d->op == '-' && d->old_no <= total)
					rm[d->old_no] = true;
				else if (d->op == '+')
					take_add = true;
			}
			if (take_add && has_rm) {
				/* added lines replace the block's removed ones */
				for (k = j; k < e; k++)
					if (hk->lines[k].op == '-' &&
					    hk->lines[k].old_no <= total)
						rm[hk->lines[k].old_no] = true;
			} else if (take_add) {
				/* for an insertion, the lines around it */
				if (last >= 1 && last <= total)
					near[last] = true;
				/*
				 * the line after it, if the diff shows one (at
				 * the end of a hunk it may be the end of the
				 * file)
				 */
				if (e < hk->nlines && last + 1 <= total)
					near[last + 1] = true;
			}
			for (k = j; k < e; k++)
				if (hk->lines[k].op == '-')
					last = hk->lines[k].old_no;
		}
	}
	use = rm;
	for (l = 1; l <= total && !rm[l]; l++)
		;
	if (l > total)
		use = near;
	/* the runs of lines, an -L each */
	for (l = 1; l <= total; l++) {
		if (!use[l])
			continue;
		ALLOC_GROW(br, nbr + 1, abr);
		memset(&br[nbr], 0, sizeof(br[nbr]));
		br[nbr].a = l;
		while (l + 1 <= total && use[l + 1])
			l++;
		br[nbr].b = l;
		*nlines += br[nbr].b - br[nbr].a + 1;
		nbr++;
	}
	if (!nbr) {
		repo_err(r, "no lines around the change to blame");
		goto out;
	}
	if (blame_file(r, fd->old_path, br, nbr, series, out, nout)) {
		blame_counts_free(*out, *nout);
		*out = NULL;
		*nout = 0;
		goto out;
	}
	if (*nout)
		qsort(*out, *nout, sizeof(**out), by_lines);
	rc = 0;
out:
	for (h = 0; h < nbr; h++)
		sb_release(&br[h].ids);
	free(br);
	free(rm);
	free(near);
	return rc;
}
