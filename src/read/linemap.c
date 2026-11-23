// SPDX-License-Identifier: MIT
/*
 * Lines of a diff and the files on either side, the pairs of a change
 * block and the words that differ in a pair.
 */
#include "read/linemap.h"
#include "base/spawn.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

size_t hunk_order(const struct hunk *h, size_t *order)
{
	size_t i = 0, n = 0, j, k, m, t;

	while (i < h->nlines) {
		if (h->lines[i].op != '-') {
			order[n++] = i++;
			continue;
		}
		/* a change block, removals i..j-1, then additions j..k-1 */
		for (j = i; j < h->nlines && h->lines[j].op == '-'; j++)
			;
		for (k = j; k < h->nlines && h->lines[k].op == '+'; k++)
			;
		m = j - i < k - j ? j - i : k - j;
		for (t = 0; t < m; t++) {
			order[n++] = i + t;
			order[n++] = j + t;
		}
		for (t = i + m; t < j; t++)
			order[n++] = t;
		for (t = j + m; t < k; t++)
			order[n++] = t;
		i = k;
	}
	return n;
}

int fdiff_map_line(const struct fdiff *m, int x)
{
	int delta = 0;
	size_t i;

	for (i = 0; m && i < m->nhunks; i++) {
		const struct hunk *h = &m->hunks[i];

		if (h->new_count && x >= h->new_start &&
		    x < h->new_start + h->new_count)
			return -1;
		if ((h->new_count && h->new_start + h->new_count <= x) ||
		    (!h->new_count && h->new_start < x))
			delta += h->old_count - h->new_count;
	}
	return x + delta;
}

int fdiff_follow_line(const struct fdiff *m, int x)
{
	int delta = 0;
	size_t i;

	for (i = 0; m && i < m->nhunks; i++) {
		const struct hunk *h = &m->hunks[i];

		if (h->old_count && x >= h->old_start &&
		    x < h->old_start + h->old_count)
			return h->new_start > 0 ? h->new_start : 1;
		if ((h->old_count && h->old_start + h->old_count <= x) ||
		    (!h->old_count && h->old_start < x))
			delta += h->new_count - h->old_count;
	}
	return x + delta;
}

int worktree_line(struct repo *r, const char *rev, const char *path, int x)
{
	struct strbuf o = STRBUF_INIT, e = STRBUF_INIT, perr = STRBUF_INIT;
	struct fdiff *files = NULL;
	struct argv a = ARGV_INIT;
	size_t n = 0;
	int res = x;

	argv_push(&a, "--literal-pathspecs");
	push_diff_args(&a);
	/* after the -U3 of push_diff_args, where the last one wins */
	argv_pushl(&a, "-U0", rev, "--", path, NULL);
	if (!run_git(&a, NULL, &o, &e) &&
	    !diff_parse(o.buf, o.len, &files, &n, &perr) && n == 1)
		res = fdiff_follow_line(&files[0], x);
	fdiff_free_array(files, n);
	argv_clear(&a);
	sb_release(&o);
	sb_release(&e);
	sb_release(&perr);
	return res;
}

long dline_partner(const struct hunk *h, size_t x)
{
	size_t i, j, k, m;

	if (x >= h->nlines || h->lines[x].op == ' ')
		return -1;
	/* the change block around x, removals i..j-1, additions j..k-1 */
	for (i = x; i > 0 && h->lines[i - 1].op != ' ' &&
		    !(h->lines[i].op == '-' && h->lines[i - 1].op == '+');
	     i--)
		;
	for (j = i; j < h->nlines && h->lines[j].op == '-'; j++)
		;
	for (k = j; k < h->nlines && h->lines[k].op == '+'; k++)
		;
	m = j - i < k - j ? j - i : k - j;
	if (x < j)
		return x - i < m ? (long)(j + (x - i)) : -1;
	return x - j < m ? (long)(i + (x - j)) : -1;
}

static bool word_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
	       (c >= '0' && c <= '9') || c == '_' || (unsigned char)c >= 0x80;
}

bool change_span(const char *a, size_t alen, const char *b, size_t blen,
		 size_t *start, size_t *aend, size_t *bend)
{
	size_t p = 0, s = 0, shorter = alen < blen ? alen : blen;

	while (p < shorter && a[p] == b[p])
		p++;
	while (s < shorter - p && a[alen - 1 - s] == b[blen - 1 - s])
		s++;
	/* for whole words, back to the start of the word the change is in */
	while (p > 0 && word_char(a[p - 1]) &&
	       ((p < alen && word_char(a[p])) || (p < blen && word_char(b[p]))))
		p--;
	while (s > 0 && word_char(a[alen - s]) &&
	       ((alen - s > p && word_char(a[alen - s - 1])) ||
		(blen - s > p && word_char(b[blen - s - 1]))))
		s--;
	/* too little in common to be worth showing */
	if ((p + s) * 4 < shorter || (p + s == alen && p + s == blen))
		return false;
	*start = p;
	*aend = alen - s;
	*bend = blen - s;
	return true;
}
