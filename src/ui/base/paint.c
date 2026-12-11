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
/* Which lines of the text D shows are lines of a diff (after a @@). */
static bool *show_body;
static size_t show_n;

void paint_show_scan(char *const *lines, size_t n)
{
	bool in = false;
	size_t i;

	free(show_body);
	show_body = xcalloc(n + 1, sizeof(*show_body));
	show_n = n;
	for (i = 0; i < n; i++) {
		const char *l = lines[i];

		if (!strncmp(l, "diff --git ", 11))
			in = false;
		else if (!strncmp(l, "@@", 2))
			in = true;
		else
			show_body[i] = in &&
				       (*l == '+' || *l == '-' || *l == ' ');
	}
}

void paint_show_done(void)
{
	free(show_body);
	show_body = NULL;
	show_n = 0;
}

static bool body_line(line_paint_fn paint, size_t k)
{
	return paint == paint_show && k < show_n && show_body[k];
}

/* A line drawn in parts, and how far it got. */
struct line_at {
	const char *l;
	size_t trail; /* text_trailing of l */
	bool body;    /* a line of a diff */
	int done;     /* the columns drawn so far */
};

/*
 * Part [pos, pos + len) of the line, drawn as a diff's text when it is a
 * diff's: the tab stops after the + or - column, and gl's marks.
 */
static int put_part(int y, int x, int maxw, struct line_at *at, size_t pos,
		    size_t len)
{
	struct diff_text dt = { 0, at->done - 1,
				at->trail > pos ? at->trail - pos : 0 };
	int used = at->body ? put_diff_text(y, x, maxw, at->l + pos, len, &dt) :
			      put_text_from(y, x, maxw, at->l + pos, len, 0);

	at->done += used;
	return used;
}

void draw_painted(int y, int x, int maxw, char *const *lines, size_t n,
		  size_t k, line_paint_fn paint)
{
	const char *l = lines[k];
	size_t len = strlen(l), pos = 0, ns, j;
	struct line_at at = { l, text_trailing(l, len), body_line(paint, k),
			      0 };
	struct span sp[16];

	ns = paint ? paint(lines, n, k, sp, ARRAY_SIZE(sp)) : 0;
	for (j = 0; j <= ns && maxw > 0; j++) {
		size_t from = j < ns ? sp[j].from : len;
		int used;

		if (from > len)
			from = len;
		if (from > pos) {
			used = put_part(y, x, maxw, &at, pos, from - pos);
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
		used = put_part(y, x, maxw, &at, pos, sp[j].to - pos);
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

/*
 * An added line of D: green, with the whitespace errors the diff panes
 * mark (draw_ws_errors) in their colour.
 */
static size_t paint_added(const char *l, struct span *sp, size_t max)
{
	size_t len = strlen(l), end = len, ns = 0, at = 0, i, j;
	attr_t add = role_attr(C_ADD), ws = role_attr(C_WS);

	if (ui.cfg.ws_trailing)
		end = text_trailing(l, len);
	for (i = 1;
	     ui.cfg.ws_space_tab && i < end && (l[i] == ' ' || l[i] == '\t');
	     i = j) {
		for (j = i; j < end && l[j] == ' '; j++)
			;
		if (j == i) {
			j++;
			continue;
		}
		if (j < end && l[j] == '\t') {
			ns = span_add(sp, ns, max, at, i, add);
			ns = span_add(sp, ns, max, i, j, ws);
			at = j;
		}
	}
	ns = span_add(sp, ns, max, at, end, add);
	return span_add(sp, ns, max, end, len, ws);
}

static size_t paint_diff(char *const *lines, size_t n, size_t i,
			 struct span *sp, size_t max)
{
	if (body_line(paint_show, i) && *lines[i] == '+')
		return paint_added(lines[i], sp, max);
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
