// SPDX-License-Identifier: MIT
/* Selections of a diff's lines by their numbers, as n12 or o3-9. */
#include "read/selection.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void sel_clear(struct fdiff *fd)
{
	size_t i, j;

	for (i = 0; i < fd->nhunks; i++)
		for (j = 0; j < fd->hunks[i].nlines; j++)
			fd->hunks[i].lines[j].sel = false;
}

size_t sel_count(const struct fdiff *fd)
{
	size_t i, j, n = 0;

	for (i = 0; i < fd->nhunks; i++)
		for (j = 0; j < fd->hunks[i].nlines; j++)
			if (fd->hunks[i].lines[j].sel &&
			    fd->hunks[i].lines[j].op != ' ')
				n++;
	return n;
}

/*
 * Position of a row on one side. Rows present on that side use their line
 * number. For ranges, a removed row sits at the new-side number of the
 * line that follows it, and an added row at the old-side number of the
 * line before it. Git lists a change as "-old... +new...", and this keeps
 * both halves of a change inside a range naming either half.
 */
static int sel_item(struct fdiff *fd, bool old, int a, int b, bool range,
		    bool ctx, struct strbuf *err)
{
	struct dline *exact = NULL;
	bool found = false;
	size_t i, j;
	int n = 0;

	for (i = 0; i < fd->nhunks; i++) {
		struct hunk *h = &fd->hunks[i];
		int next_new;
		int prev_old;

		next_new = h->new_count ? h->new_start : h->new_start + 1;
		prev_old = h->old_count ? h->old_start - 1 : h->old_start;

		for (j = 0; j < h->nlines; j++) {
			struct dline *d = &h->lines[j];
			int no = old ? d->old_no : d->new_no, pos = no;

			if (!no)
				pos = old ? prev_old : next_new;
			if (d->op != '-')
				next_new = d->new_no + 1;
			if (d->op != '+')
				prev_old = d->old_no;

			if (!range) {
				/* a single number names exactly one line */
				if (no == a)
					exact = d;
				continue;
			}
			if (pos < a || pos > b)
				continue;
			if (no)
				found = true;
			if (d->op == ' ' && !ctx)
				continue;
			if (!d->sel && d->op != ' ')
				n++;
			d->sel = true;
		}
	}
	if (!range) {
		if (!exact) {
			sb_addf(err, "%c%d is not in the diff", old ? 'o' : 'n',
				a);
			return -1;
		}
		if (exact->op == ' ' && !ctx) {
			sb_addf(err, "%c%d is an unchanged context line",
				old ? 'o' : 'n', a);
			return -1;
		}
		if (!exact->sel && exact->op != ' ')
			n++;
		exact->sel = true;
		return n;
	}
	if (!found) {
		sb_addf(err, "%c%d-%d is not in the diff", old ? 'o' : 'n', a,
			b);
		return -1;
	}
	return n;
}

int sel_apply(struct fdiff *fd, const char *spec, struct strbuf *err)
{
	return sel_apply_ex(fd, spec, false, err);
}

bool sel_side(const char **p, bool *old)
{
	static const struct {
		const char *s;
		bool old;
	} pfx[] = { { "new:", false },
		    { "old:", true },
		    { "n", false },
		    { "o", true } };
	size_t i;

	for (i = 0; i < ARRAY_SIZE(pfx); i++) {
		if (starts_with(*p, pfx[i].s)) {
			*p += strlen(pfx[i].s);
			*old = pfx[i].old;
			return true;
		}
	}
	return false;
}

int sel_apply_ex(struct fdiff *fd, const char *spec, bool ctx,
		 struct strbuf *err)
{
	const char *p = spec;
	int total = 0;

	if (!*p) {
		sb_adds(err, "empty selection");
		return -1;
	}
	while (*p) {
		bool old = false, range = false;
		int a, b, n;

		if (*p == 'L' || (p[0] == '-' && p[1] == 'L')) {
			sb_addf(err,
				"'%s': selections are now n<N> (new side) "
				"and o<N> (old side), e.g. o12,n12",
				spec);
			return -1;
		}
		if (!sel_side(&p, &old)) {
			sb_addf(err,
				"bad selection '%s' (expected n<N>, o<N>, "
				"ranges like n<A>-<B>, comma separated)",
				spec);
			return -1;
		}
		if (parse_int(p, &p, &a) || a < 1) {
			sb_addf(err, "bad line number in '%s'", spec);
			return -1;
		}
		b = a;
		if (*p == '-') {
			range = true;
			p++;
			if (parse_int(p, &p, &b) || b < a) {
				sb_addf(err, "bad range in '%s'", spec);
				return -1;
			}
		}
		if (*p == ',') {
			p++;
		} else if (*p) {
			sb_addf(err, "bad selection '%s'", spec);
			return -1;
		}
		n = sel_item(fd, old, a, b, range, ctx, err);
		if (n < 0)
			return -1;
		total += n;
	}
	return total;
}
