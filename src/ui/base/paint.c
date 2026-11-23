// SPDX-License-Identifier: MIT
/* Colours of the lines of text windows, a commit shown, search hits, absorb. */
#include "ui/base/paint.h"
#include "ui/ui_int.h"
#include "ui/base/text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Line k of lines at (y, x) in at most maxw columns, the parts paint
 * returns in their attributes and the rest plain.
 */
void draw_painted(int y, int x, int maxw, char *const *lines, size_t n,
		  size_t k, line_paint_fn paint)
{
	const char *l = lines[k];
	struct span sp[16];
	size_t ns = paint ? paint(lines, n, k, sp, ARRAY_SIZE(sp)) : 0;
	size_t len = strlen(l), pos = 0, j;

	for (j = 0; j <= ns && maxw > 0; j++) {
		size_t from = j < ns ? sp[j].from : len;
		int used;

		if (from > len)
			from = len;
		if (from > pos) {
			used = put_text_from(y, x, maxw, l + pos, from - pos,
					     0);
			x += used;
			maxw -= used;
			pos = from;
		}
		if (j == ns || maxw <= 0)
			break;
		if (sp[j].to > len)
			sp[j].to = len;
		if (sp[j].to <= pos)
			continue;
		attron(sp[j].a);
		used = put_text_from(y, x, maxw, l + pos, sp[j].to - pos, 0);
		attroff(sp[j].a);
		x += used;
		maxw -= used;
		pos = sp[j].to;
	}
}

/* One part [from, to) in a. Returns the number of parts up to now. */
static size_t span_add(struct span *sp, size_t ns, size_t max, size_t from,
		       size_t to, attr_t a)
{
	if (ns < max && to > from && a) {
		sp[ns].from = from;
		sp[ns].to = to;
		sp[ns].a = a;
		ns++;
	}
	return ns;
}

/*
 * A line of a diff, with bold headers and coloured removed, added and @@
 * lines.
 */
static attr_t diff_attr(const char *l)
{
	if (!strncmp(l, "+++ ", 4) || !strncmp(l, "--- ", 4) ||
	    !strncmp(l, "diff --git ", 11))
		return A_BOLD;
	if (*l == '+')
		return role_attr(C_ADD);
	if (*l == '-')
		return role_attr(C_DEL);
	if (!strncmp(l, "@@", 2))
		return role_attr(C_HUNK);
	return 0;
}

static size_t paint_diff(char *const *lines, size_t n, size_t i,
			 struct span *sp, size_t max)
{
	return span_add(sp, 0, max, 0, strlen(lines[i]), diff_attr(lines[i]));
}

/* A "Name-Of: value" trailer line of a message, indented by 4. */
static bool trailer_line(const char *l)
{
	const char *p = l + 4;

	if (strncmp(l, "    ", 4) || !isupper((unsigned char)*p))
		return false;
	while (isalnum((unsigned char)*p) || *p == '-')
		p++;
	return p[0] == ':' && p[1] == ' ';
}

/*
 * git show as D shows it, coloured as git colours it. The commit id, the
 * author dim, the subject bold, trailers, the stat's + and -, then the
 * diff.
 */
size_t paint_show(char *const *lines, size_t n, size_t i, struct span *sp,
		  size_t max)
{
	const char *l = lines[i];
	size_t len = strlen(l);
	size_t ns = 0;
	size_t j;

	if (!strncmp(l, "commit ", 7))
		return span_add(sp, 0, max, 7, len, role_attr(C_ID));
	if (!strncmp(l, "Author: ", 8) || !strncmp(l, "Date: ", 6))
		return span_add(sp, 0, max, 0, len, role_attr(C_DIM));
	if (!strncmp(l, "    ", 4)) {
		/* the first line of the message follows the header */
		j = i;
		while (j > 0 && !*lines[j - 1])
			j--;
		if (j > 0 && (!strncmp(lines[j - 1], "Author: ", 8) ||
			      !strncmp(lines[j - 1], "Date: ", 6)))
			return span_add(sp, 0, max, 4, len, A_BOLD);
		if (trailer_line(l))
			return span_add(sp, 0, max, 4, len, role_attr(C_HUNK));
		return 0;
	}
	/* the + and - of a stat line such as " path | 12 +++--" */
	if (*l == ' ' && strstr(l, " | ")) {
		const char *bar = strstr(l, " | ") + 3, *p;

		for (p = bar; *p; p++) {
			size_t k = (size_t)(p - l), e = k;

			if (*p != '+' && *p != '-')
				continue;
			while (l[e] == *p)
				e++;
			ns = span_add(sp, ns, max, k, e,
				      role_attr(*p == '+' ? C_ADD : C_DEL));
			p = l + e - 1;
		}
		return ns;
	}
	if (*l == ' ' && strstr(l, " changed"))
		return span_add(sp, 0, max, 0, len, role_attr(C_DIM));
	return paint_diff(lines, n, i, sp, max);
}

/*
 * A search hit, "path:n12: +text" or c3 for a conflict. The place is
 * coloured as git grep colours a file name, the text as a diff line.
 */
size_t paint_hit(char *const *lines, size_t n, size_t i, struct span *sp,
		 size_t max)
{
	const char *l = lines[i], *p, *q = NULL;
	size_t ns;

	/* the last ":<n|o|c><digits>: " is the place (a path has colons) */
	for (p = l + strlen(l); p-- > l;) {
		if (p[0] != ':' || !strchr("noc", p[1]))
			continue;
		for (q = p + 2; isdigit((unsigned char)*q); q++)
			;
		if (q > p + 2 && q[0] == ':' && q[1] == ' ')
			break;
	}
	if (p < l || !q)
		return 0;
	/* the text after ": " */
	p = q + 2;
	ns = span_add(sp, 0, max, 0, (size_t)(p - l), role_attr(C_HUNK));
	if (*p == '+' || *p == '-')
		ns = span_add(sp, ns, max, (size_t)(p - l), strlen(l),
			      role_attr(*p == '+' ? C_ADD : C_DEL));
	return ns;
}

/* absorb's plan, where "path:12 -> commit" goes and "... stays: why" stays. */
size_t paint_absorb(char *const *lines, size_t n, size_t i, struct span *sp,
		    size_t max)
{
	const char *l = lines[i], *p;

	if ((p = strstr(l, " -> ")))
		return span_add(sp, 0, max, (size_t)(p - l) + 4, strlen(l),
				role_attr(C_ADD));
	if ((p = strstr(l, " stays: ")))
		return span_add(sp, 0, max, (size_t)(p - l) + 1, strlen(l),
				role_attr(C_DIM));
	return 0;
}
