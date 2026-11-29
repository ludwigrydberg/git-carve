// SPDX-License-Identifier: MIT
/* A conflicted file as its regions, ours and theirs, for a frontend. */
#include "change/conflictview.h"
#include "change/conflict.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void crow_add(struct crow **v, size_t *n, size_t *alloc, char *text,
		     int style, size_t num)
{
	ALLOC_GROW(*v, *n + 1, *alloc);
	(*v)[*n].text = text;
	(*v)[*n].style = style;
	(*v)[*n].num = num;
	(*n)++;
}

/* One side of a conflict, a row per line prefixed with mark. */
static void conflict_side(struct crow **v, size_t *n, size_t *alloc, size_t num,
			  int style, char mark, const char *s, size_t len)
{
	const char *pos = s, *end = s + len, *l;
	size_t ll;

	while ((l = next_line(&pos, end, &ll))) {
		struct strbuf sb = STRBUF_INIT;

		if (ll && l[ll - 1] == '\r')
			ll--;
		sb_addf(&sb, "%c %.*s", mark, (int)ll, l);
		crow_add(v, n, alloc, sb_detach(&sb), style, num);
	}
}

/*
 * The numbers conflicts had when the file was first shown. Resolving
 * conflict 1 of 2 leaves the other one "conflict 2 of 2", not a new
 * "conflict 1 of 1". They are kept while the file's count matches what O
 * and T left, and any other change, such as an editor or a new merge,
 * starts afresh.
 */
static struct cnum *cnum_get(struct conflict_numbers *nums, const char *path,
			     size_t nc)
{
	struct cnum *c = NULL;
	size_t i, left;

	for (i = 0; i < nums->n; i++)
		if (!strcmp(nums->v[i].path, path))
			c = &nums->v[i];
	if (!c) {
		nums->v = xrealloc(nums->v, (nums->n + 1) * sizeof(*nums->v));
		c = &nums->v[nums->n++];
		c->path = xstrdup(path);
		c->total = 0;
		c->done = NULL;
	}
	for (left = 0, i = 0; c->done && i < c->total; i++)
		left += !c->done[i];
	if (left != nc || !nc) {
		free(c->done);
		c->total = nc;
		c->done = xcalloc(nc ? nc : 1, sizeof(*c->done));
	}
	return c;
}

size_t conflict_number(struct conflict_numbers *nums, const char *path,
		       size_t nc, size_t i, size_t *total)
{
	const struct cnum *c = cnum_get(nums, path, nc);
	size_t k, n = i;

	*total = c->total;
	for (k = 0; k < c->total; k++) {
		if (c->done[k])
			continue;
		if (!n--)
			return k + 1;
	}
	*total = nc;
	return i + 1;
}

void conflict_resolved(struct conflict_numbers *nums, const char *path,
		       size_t nc, size_t i)
{
	struct cnum *c = cnum_get(nums, path, nc);
	size_t total;
	size_t k;

	k = conflict_number(nums, path, nc, i, &total);

	if (k && k <= c->total)
		c->done[k - 1] = true;
}

void conflict_numbers_free(struct conflict_numbers *nums)
{
	size_t i;

	for (i = 0; i < nums->n; i++) {
		free(nums->v[i].path);
		free(nums->v[i].done);
	}
	free(nums->v);
	nums->v = NULL;
	nums->n = 0;
}

size_t conflict_view(struct conflict_numbers *nums, const char *path,
		     struct crow **out)
{
	struct strbuf data = STRBUF_INIT, sb = STRBUF_INIT;
	size_t n = 0, nc = 0, alloc = 0, i, total, num;
	struct conflict *c = NULL;

	*out = NULL;
	if (!read_file(path, &data))
		nc = conflicts_parse(sb_str(&data), data.len, &c);
	if (!nc) {
		sb_adds(&sb, "(unmerged, no conflict markers in the file: "
			     "{take-ours} / {take-theirs} in the Files pane "
			     "take a whole side)");
		crow_add(out, &n, &alloc, sb_detach(&sb), CROW_NOTE, 0);
		goto done;
	}
	conflict_number(nums, path, nc, 0, &total);
	if (total > nc)
		sb_addf(&sb, "(unmerged: %zu of %zu conflicts left; ", nc,
			total);
	else
		sb_addf(&sb, "(unmerged: %zu conflict%s; ", nc,
			nc == 1 ? "" : "s");
	sb_adds(&sb, "{take-ours} / {take-theirs} take ours / theirs for the "
		     "one under the cursor)");
	crow_add(out, &n, &alloc, sb_detach(&sb), CROW_NOTE, 0);
	for (i = 0; i < nc; i++) {
		const struct conflict *k = &c[i];
		const char *d = sb_str(&data);

		num = conflict_number(nums, path, nc, i, &total);
		sb_addf(&sb,
			"conflict %zu of %zu, line %d: < ours %s, > "
			"theirs %s",
			num, total, k->line, k->ours_label, k->theirs_label);
		crow_add(out, &n, &alloc, sb_detach(&sb), CROW_HEAD, i + 1);
		conflict_side(out, &n, &alloc, i + 1, CROW_OURS, '<',
			      d + k->ours, k->ours_end - k->ours);
		conflict_side(out, &n, &alloc, i + 1, CROW_BASE, '|',
			      d + k->base, k->base_end - k->base);
		conflict_side(out, &n, &alloc, i + 1, CROW_THEIRS, '>',
			      d + k->theirs, k->theirs_end - k->theirs);
	}
done:
	conflicts_free(c, nc);
	sb_release(&data);
	sb_release(&sb);
	return n;
}

void crows_free(struct crow *v, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		free(v[i].text);
	free(v);
}

size_t conflicts_in(const char *path)
{
	struct strbuf data = STRBUF_INIT;
	struct conflict *c = NULL;
	size_t nc = 0;

	if (!read_file(path, &data))
		nc = conflicts_parse(sb_str(&data), data.len, &c);
	conflicts_free(c, nc);
	sb_release(&data);
	return nc;
}

void resolve_message(const char *side, size_t num, size_t total,
		     const char *path, bool staged, struct strbuf *out)
{
	if (num)
		sb_addf(out, "took %s for conflict %zu of %zu in %s", side, num,
			total, path);
	else
		sb_addf(out, "took %s for %s", side, path);
	if (staged)
		sb_adds(out, "; resolved and staged");
}
