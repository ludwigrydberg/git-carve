// SPDX-License-Identifier: MIT
/*
 * The view of a file's diff kept across reloads and across files. A spot
 * is the line under the cursor and the row of the screen it is on. After
 * Space, an edit or more context the cursor is found again on that line,
 * at the same height. A file the cursor comes back to shows where it was
 * left, and one seen for the first time starts at its first change.
 *
 * A line is found again by its number on the side of the diff that the
 * operations leave alone. That is the work tree for the unstaged diff and
 * a commit's diff, and HEAD for the staged diff. Staging changes the index
 * and with it the numbers on the other side. A removed line has no number
 * on the work-tree side and goes by the number of the line it stands
 * before. Its text tells it apart from the lines at the same place, and
 * finds it again when an edit moved it.
 */
#include <stdlib.h>
#include <string.h>

#include "base/util.h"
#include "ui/view/dview.h"

struct dspot {
	char *key;
	int pos;      /* its number on the side that stays, see above */
	char op;      /* ' ', '+' or '-', 0 for no line */
	char *text;   /* the line's text */
	size_t row;   /* the row, for a pane without lines */
	size_t above; /* rows the cursor is above that line, a hunk's head */
	long off;     /* screen rows from the top of the pane to the cursor */
};

/* The spots of the files seen, the most recent last. */
#define DVIEW_MAX 128
/* How far an edit may have moved a line that is still found by its text */
#define DVIEW_REACH 200
static struct dspot spots[DVIEW_MAX];
static size_t nspots;

static const struct dline *row_line(const struct dpane *dp, size_t k)
{
	const struct row *rw = &dp->rows[k];

	if (!dp->fd || rw->kind != R_LINE || rw->h >= dp->fd->nhunks ||
	    rw->j >= dp->fd->hunks[rw->h].nlines)
		return NULL;
	return &dp->fd->hunks[rw->h].lines[rw->j];
}

static int stable_no(const struct dpane *dp, const struct dline *d)
{
	return dp->cached ? d->old_no : d->new_no;
}

/*
 * The position of every row, by the side that stays. A row without a
 * number there takes the number of the next line that has one, or one
 * past the last before it at the end.
 */
static int *positions(const struct dpane *dp)
{
	int *pos = xcalloc(dp->nrows + 1, sizeof(*pos)), next = 0, last = 0;
	size_t k;

	for (k = dp->nrows; k-- > 0;) {
		const struct dline *d = row_line(dp, k);

		if (d && stable_no(dp, d))
			next = stable_no(dp, d);
		pos[k] = next;
	}
	for (k = 0; k < dp->nrows; k++) {
		const struct dline *d = row_line(dp, k);
		int n = d ? stable_no(dp, d) : 0;

		if (n)
			last = n;
		else if (!pos[k])
			pos[k] = last + 1;
	}
	return pos;
}

static bool same_text(const struct dline *d, const char *text)
{
	return text && d->len == strlen(text) && !memcmp(d->text, text, d->len);
}

/*
 * The spot of the cursor, by the first line at or below it, or else the
 * last one above it. False when the pane has no rows.
 */
static bool take_spot(const struct dpane *dp, struct dspot *s)
{
	const struct dline *d = NULL;
	size_t k, at = 0;
	int *pos;

	if (!dp->nrows || dp->cur >= dp->nrows)
		return false;
	s->above = 0;
	for (k = dp->cur; !d && k < dp->nrows; k++)
		if ((d = row_line(dp, k))) {
			s->above = k - dp->cur;
			at = k;
		}
	for (k = dp->cur; !d && k-- > 0;)
		if ((d = row_line(dp, k)))
			at = k;
	s->op = d ? d->op : 0;
	s->text = d ? xstrndup(d->text, d->len) : NULL;
	pos = positions(dp);
	s->pos = d ? pos[at] : 0;
	free(pos);
	s->row = dp->cur;
	s->off = (long)(dp->cur - (dp->cur >= dp->top ? dp->top : dp->cur)) +
		 dview_above(dp);
	return true;
}

/*
 * The row of the spot's line: the nearest with its text and kind (at its
 * place, or moved by an edit), else the nearest line to its place. Between
 * two as near the one after wins, as the cursor goes on after Space, and
 * then the one with the same text (a line just staged is context now).
 */
static size_t near_row(const struct dpane *dp, const struct dspot *s)
{
	size_t k, best = s->row < dp->nrows ? s->row : 0, same = 0;
	long dist = -1, same_dist = -1;
	int *pos;

	if (!s->op)
		return best;
	pos = positions(dp);
	for (k = 0; k < dp->nrows; k++) {
		const struct dline *d = row_line(dp, k);
		long n;

		if (!d)
			continue;
		/* by place, then after before, then the same text first */
		n = 4L * (pos[k] - s->pos);
		n = (n < 0 ? 2 - n : n) + !same_text(d, s->text);
		if (d->op == s->op && same_text(d, s->text) &&
		    n <= 4 * DVIEW_REACH + 3 &&
		    (same_dist < 0 || n < same_dist)) {
			same = k;
			same_dist = n;
		}
		if (dist < 0 || n < dist) {
			best = k;
			dist = n;
		}
	}
	free(pos);
	return same_dist >= 0 ? same : best;
}

/* The first changed line of the pane, else its first row. */
static size_t first_change(const struct dpane *dp)
{
	size_t k;

	for (k = 0; k < dp->nrows; k++) {
		const struct dline *d = row_line(dp, k);

		if (d && d->op != ' ')
			return k;
	}
	return 0;
}

static void place(struct dpane *dp, const struct dspot *s)
{
	if (!dp->nrows)
		return;
	dp->cur = near_row(dp, s);
	if (dp->cur >= s->above)
		dp->cur -= s->above;
	dp->lead = 0;
	dp->above_hidden = false;
	if ((long)dp->cur >= s->off) {
		dp->top = dp->cur - (size_t)s->off;
	} else {
		dp->top = 0;
		/* the end of the file before above it, in the view of all */
		if (ui.all_files)
			dp->lead = (int)(s->off - (long)dp->cur);
	}
}

static struct dspot *spot_find(const char *key)
{
	size_t i;

	for (i = 0; i < nspots; i++)
		if (!strcmp(spots[i].key, key))
			return &spots[i];
	return NULL;
}

static void drop_spot(struct dspot *s)
{
	free(s->key);
	free(s->text);
	memmove(s, s + 1, (size_t)(spots + nspots - s - 1) * sizeof(*s));
	nspots--;
}

static void spot_remember(const struct dpane *dp)
{
	struct dspot s, *old;

	if (!dp->shown || !take_spot(dp, &s))
		return;
	old = spot_find(dp->shown);
	if (old)
		drop_spot(old);
	else if (nspots == DVIEW_MAX)
		drop_spot(&spots[0]);
	s.key = xstrdup(dp->shown);
	spots[nspots++] = s;
}

/* A file's key, by the commit it is shown of and the side. */
static char *key_of(const char *path, bool cached)
{
	struct strbuf sb = STRBUF_INIT;

	if (!path)
		return NULL;
	if (ui.path_commit && !cached)
		sb_addf(&sb, "commit %s", ui.ccommit ? ui.ccommit : "HEAD");
	else
		sb_adds(&sb, cached ? "staged" : "unstaged");
	sb_addf(&sb, "\n%s", path);
	return sb_detach(&sb);
}

void dview_before(struct dpane *dp)
{
	spot_remember(dp);
	/* a pane that showed no file starts anew, see dview_after */
	dp->fresh = !dp->shown;
	if (dp->fresh)
		dp->cur = dp->top = 0;
	free(dp->shown);
	dp->shown = NULL;
}

void dview_after(struct dpane *dp, const char *path, bool cached)
{
	char *key = key_of(path, cached);
	const struct dspot *s = key ? spot_find(key) : NULL;

	if (s)
		place(dp, s);
	else if (dp->fresh && dp->fd)
		dp->cur = first_change(dp);
	dp->fresh = false;
	dp->shown = key;
}

void dview_leave(void)
{
	int i;

	for (i = 0; i < 2; i++) {
		struct dpane *dp = &ui.dp[i];

		spot_remember(dp);
		free(dp->shown);
		dp->shown = NULL;
		dp->cur = dp->top = 0;
		dp->lead = 0;
		dp->above_hidden = false;
		dp->ranging = false;
	}
}

int dview_above(const struct dpane *dp)
{
	if (!dp->edges)
		return dp->lead;
	return dp->top == 0 && !dp->above_hidden;
}

size_t dview_vtop(const struct dpane *dp)
{
	if (!dp->edges)
		return dp->top;
	return dp->top ? dp->top + 1 : dp->above_hidden;
}

void dview_set_vtop(struct dpane *dp, size_t vtop)
{
	if (!dp->edges) {
		dp->top = vtop;
		return;
	}
	dp->top = vtop > 1 ? vtop - 1 : 0;
	dp->above_hidden = vtop == 1;
}

void dview_show_hunk(struct dpane *dp)
{
	size_t first, last, h = dp->h > 0 ? (size_t)dp->h : 1;

	if (!dp->nrows || dp->cur >= dp->nrows)
		return;
	for (first = dp->cur; first > 0 && dp->rows[first].kind != R_HUNK;)
		first--;
	for (last = dp->cur + 1;
	     last < dp->nrows && dp->rows[last].kind != R_HUNK;)
		last++;
	last--;
	dp->lead = 0;
	if (last - first + 1 > h) {
		dp->top = dp->cur > h / 2 ? dp->cur - h / 2 : 0;
		return;
	}
	if (first < dp->top)
		dp->top = first;
	if (last >= dp->top + h)
		dp->top = last + 1 - h;
}

/* The text of each line row with its kind, one string per row. */
static char **row_texts(const struct dpane *dp)
{
	char **t = xcalloc(dp->nrows + 1, sizeof(*t));
	size_t k;

	for (k = 0; k < dp->nrows; k++) {
		const struct dline *d = row_line(dp, k);
		struct strbuf sb = STRBUF_INIT;

		sb_addf(&sb, "%c", d ? d->op : '@');
		if (d)
			sb_addf(&sb, "%.*s", (int)d->len, d->text);
		t[k] = sb_detach(&sb);
	}
	return t;
}

void dview_mark(struct dpane *dp, struct dview_mark *m)
{
	m->dp = dp;
	m->shown = dp && dp->shown ? xstrdup(dp->shown) : NULL;
	m->n = dp ? dp->nrows : 0;
	m->text = dp ? row_texts(dp) : NULL;
}

void dview_to_change(struct dview_mark *m)
{
	struct dpane *dp = m->dp;
	size_t k, i;
	char **now;

	/* the file shown is no longer the one marked */
	if (!dp || !m->shown || !dp->shown || strcmp(m->shown, dp->shown)) {
		dview_mark_free(m);
		return;
	}
	now = row_texts(dp);
	for (k = 0; k < dp->nrows && k < m->n; k++)
		if (strcmp(now[k], m->text[k]))
			break;
	/* the first line that differs, when anything does */
	if (k < dp->nrows || k < m->n) {
		for (i = k < dp->nrows ? k : dp->nrows - 1;
		     dp->nrows && i < dp->nrows && !row_line(dp, i); i++)
			;
		if (dp->nrows)
			dp->cur = i < dp->nrows ? i : dp->nrows - 1;
		dp->land = true;
	}
	for (k = 0; k < dp->nrows; k++)
		free(now[k]);
	free(now);
	dview_mark_free(m);
}

void dview_mark_free(struct dview_mark *m)
{
	size_t k;

	for (k = 0; m->text && k < m->n; k++)
		free(m->text[k]);
	free(m->text);
	free(m->shown);
	m->text = NULL;
	m->shown = NULL;
	m->n = 0;
}

void dview_free(void)
{
	while (nspots)
		drop_spot(&spots[nspots - 1]);
	free(ui.dp[0].shown);
	free(ui.dp[1].shown);
	ui.dp[0].shown = ui.dp[1].shown = NULL;
}
