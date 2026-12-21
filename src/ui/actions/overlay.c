// SPDX-License-Identifier: MIT
/*
 * What asks the user on top of the screen: the prompt line, and the list
 * overlay with its pickers and views.
 */
#include "ui/actions/overlay.h"
#include "ui/base/paint.h"
#include "ui/ui_int.h"
#include "ui/draw/draw.h"
#include "ui/view/state.h"
#include "ops/blame.h"
#include "shared/rebase.h"
#include "base/revs.h"
#include "ui/base/text.h"
#include "ui/draw/frame.h"
#include "ui/base/guard.h"
#include "ui/base/msg.h"
#include "read/selection.h"
#include "ui/base/input.h"
#include "ui/view/focus.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum ov_mode { OV_PICK, OV_VIEW, OV_CONFIRM };

/* Read a line at the bottom of the screen. Returns false on Esc. */
bool prompt(const char *question, char *buf, size_t sz)
{
	buf[0] = '\0';
	return prompt_live(question, buf, sz, NULL);
}

/*
 * A line read at the bottom, starting from what buf holds. changed(buf) is
 * called on every change and the screen is drawn again under the line, for
 * a filter as it is typed.
 */
bool prompt_live(const char *question, char *buf, size_t sz,
		 void (*changed)(const char *text))
{
	struct strbuf q = STRBUF_INIT;
	size_t n = strlen(buf);
	const char *label;
	bool ok = false;
	int c;

	keys_subst(&ui.keys, question, &q, false);
	label = sb_str(&q);
	for (;;) {
		if (changed)
			draw();
		move(LINES - 1, 0);
		clrtoeol();
		puts_at(LINES - 1, 0, COLS, label);
		puts_at(LINES - 1, (int)strlen(label), COLS, buf);
		curs_set(1);
		refresh();
		c = user_key();
		curs_set(0);
		if (c == '\n' || c == '\r' || c == KEY_ENTER) {
			ok = true;
			break;
		}
		if (c == 27)
			break;
		if (c == KEY_RESIZE)
			continue;
		if (c == KEY_BACKSPACE || c == 127 || c == 8) {
			if (!n)
				break;
			buf[--n] = '\0';
			if (changed)
				changed(buf);
			continue;
		}
		if (c >= 0x20 && c < 0x100 && n + 1 < sz) {
			buf[n++] = (char)c;
			buf[n] = '\0';
			if (changed)
				changed(buf);
		}
	}
	sb_release(&q);
	return ok;
}

/* The action of key c in an overlay. A prefix (g of gg) reads its sequence. */
enum action overlay_action(int c)
{
	enum action act = key_action(&ui.keys, c);

	if (act == ACT_PREFIX)
		act = key_seq_action(&ui.keys, c, user_key());
	return act;
}

/*
 * A key of a picker's own, such as b in the commit picker. fn gets the
 * cursor and returns the new one, or -1 when it stays, with a line for the
 * footer in note.
 */
/* A hook's answer that closes the list, for it to be built again. */
#define OV_AGAIN (-2)

struct ov_hook {
	int key;
	const char *foot; /* what the footer says it does */
	long (*fn)(void *ctx, size_t cur, char *note, size_t sz);
	void *ctx;
	const char *note; /* the footer's note when the list opens, or NULL */
	const int *row_keys; /* a key for each line, which chooses it */
};

static long list_overlay(const char *title, char *const *lines, size_t n,
			 size_t cur, enum ov_mode mode, const char *verb,
			 line_paint_fn paint, const struct ov_hook *hook);

/* A hook of key, with foot in the footer, that runs fn. */
static struct ov_hook hook_of(int key, const char *foot,
			      long (*fn)(void *, size_t, char *, size_t))
{
	struct ov_hook h = { .key = key, .foot = foot, .fn = fn };

	return h;
}

/* A choice cancelled declines the action, as a no does (guard.h). */
static long picked(long k)
{
	if (k < 0)
		ui.declined = true;
	return k;
}

long pick_list(const char *title, char *const *lines, size_t n, size_t cur,
	       line_paint_fn paint)
{
	return picked(
		list_overlay(title, lines, n, cur, OV_PICK, NULL, paint, NULL));
}

long pick_keyed(const char *title, const char *foot, char *const *lines,
		size_t n, const int *keys)
{
	/* a key getch() never gives: no hook of its own */
	struct ov_hook hook = hook_of(INT_MIN, foot, NULL);

	hook.row_keys = keys;
	return list_overlay(title, lines, n, 0, OV_PICK, NULL, NULL, &hook);
}

/*
 * A key of a keyed list (pick_keyed) other than its own movement and
 * cancel keys: the line it chooses, or -1 for one it ignores.
 */
static long keyed_row(const struct ov_hook *hook, size_t n, int c)
{
	enum action a = key_action(&ui.keys, c);
	size_t i;

	if (c == 'j' || c == 'k' || c == 'q' || c == 27 || c == KEY_DOWN ||
	    c == KEY_UP || a == ACT_DOWN || a == ACT_UP || a == ACT_QUIT)
		return -1;
	for (i = 0; i < n; i++)
		if (hook->row_keys[i] == c)
			return (long)i;
	return -1;
}

/*
 * The action of key c in a list, with in *pick the line a keyed list's
 * key chooses or -1. A keyed list takes j, k and q as moving and closing
 * and no other action, since its own keys may be bound to one.
 */
static enum action list_key(const struct ov_hook *hook, size_t n, int c,
			    long *pick)
{
	enum action a = key_action(&ui.keys, c);

	*pick = -1;
	if (!hook || !hook->row_keys)
		return overlay_action(c);
	*pick = keyed_row(hook, n, c);
	if (c == 'j' || a == ACT_DOWN)
		return ACT_DOWN;
	if (c == 'k' || a == ACT_UP)
		return ACT_UP;
	if (c == 'q')
		return ACT_QUIT;
	return a == ACT_QUIT ? ACT_QUIT : ACT_NONE;
}

/* / in pick_filtered: the filter typed, the list built again. */
static long filter_typed(void *ctx, size_t cur, char *note, size_t sz)
{
	(void)cur;
	(void)note;
	(void)sz;
	prompt_live("filter: ", ctx, 256, NULL);
	return OV_AGAIN;
}

long pick_filtered(const char *title, char *const *lines, size_t n,
		   bool keep_last)
{
	struct ov_hook hook = hook_of('/', "/: filter", filter_typed);
	char **shown = xcalloc(n + 1, sizeof(*shown));
	size_t *at = xcalloc(n + 1, sizeof(*at));
	char filter[256] = "", was[256] = "";
	struct strbuf t = STRBUF_INIT;
	size_t m = 0, i;
	long k;

	hook.ctx = filter;
	do {
		for (m = i = 0; i < n; i++)
			if (smart_match(lines[i], strlen(lines[i]), filter) ||
			    (keep_last && i == n - 1)) {
				at[m] = i;
				shown[m++] = lines[i];
			}
		/* nothing matches: the filter before */
		if (!m && strcmp(filter, was)) {
			memcpy(filter, was, sizeof(filter));
			k = OV_AGAIN;
			continue;
		}
		memcpy(was, filter, sizeof(was));
		sb_reset(&t);
		sb_adds(&t, title);
		if (*filter)
			sb_addf(&t, " (filter: %s)", filter);
		k = list_overlay(t.buf, shown, m, 0, OV_PICK, NULL, NULL,
				 &hook);
	} while (k == OV_AGAIN);
	k = picked(k >= 0 && (size_t)k < m ? (long)at[k] : -1);
	free(shown);
	free(at);
	sb_release(&t);
	return k;
}

/*
 * Text to read, each line painted by paint or plain for NULL. The movement
 * keys scroll and any other key closes.
 */
void view_lines_paint(const char *title, char *const *lines, size_t n,
		      line_paint_fn paint)
{
	list_overlay(title, lines, n, 0, OV_VIEW, NULL, paint, NULL);
}

/*
 * A question over lines to read. Enter answers yes, as the footer says
 * with "Enter: verb", and Esc no. The movement keys scroll.
 */
bool confirm_list(const char *title, char *const *lines, size_t n,
		  const char *verb, line_paint_fn paint)
{
	return guard_yes(list_overlay(title, lines, n, 0, OV_CONFIRM, verb,
				      paint, NULL) == 0);
}

/*
 * A list overlay, moved through with the movement keys, where Enter
 * chooses. Returns the chosen index, or -1 when cancelled (Esc, quit) or
 * the screen is too small.
 */
/* hook's key: the cursor moved where it says, true to build the list again. */
static bool run_hook(const struct ov_hook *hook, size_t *cur, size_t n,
		     char *note, size_t sz)
{
	long k = hook->fn(hook->ctx, *cur, note, sz);

	if (k >= 0 && (size_t)k < n)
		*cur = (size_t)k;
	return k == OV_AGAIN;
}

/*
 * The title of a list w columns wide in out, as it is (a subject in it
 * may hold {undo}), whole on up to three lines, else cut on one. Returns
 * the number of lines.
 */
static int title_lines(const char *title, int w, struct strbuf *out)
{
	int n;

	n = w >= 20 ? fit_question(title, w - 4, 3, out) : 0;
	if (!n) {
		sb_reset(out);
		sb_adds(out, title);
		n = 1;
	}
	return n;
}

/* How many lines title takes in a list w columns wide. */
static int title_height(const char *title, int w)
{
	struct strbuf t = STRBUF_INIT;
	int n = title_lines(title, w, &t);

	sb_release(&t);
	return n;
}

/* The title of a list w columns wide from row y down, in bold. */
static void draw_title(const char *title, int y, int x, int w)
{
	struct strbuf t = STRBUF_INIT;
	const char *p;
	size_t len;
	char *one;

	title_lines(title, w, &t);
	attron(A_BOLD);
	for (p = t.buf; *p; p += len + (p[len] ? 1 : 0)) {
		len = strcspn(p, "\n");
		one = xstrndup(p, len);
		puts_at(y++, x + 2, w - 4, one);
		free(one);
	}
	attroff(A_BOLD);
	sb_release(&t);
}

/* The zoom key as bound ("o"), for the footer. */
static void zoom_key_name(char *buf, size_t sz)
{
	struct strbuf zk = STRBUF_INIT;

	keys_subst(&ui.keys, "{zoom}", &zk, false);
	snprintf(buf, sz, "%s", sb_str(&zk));
	sb_release(&zk);
}

/* The footer's note when a list opens: the hook's, if any. */
static void open_note(const struct ov_hook *hook, char *note, size_t sz)
{
	snprintf(note, sz, "%s", hook && hook->note ? hook->note : "");
}

/*
 * The footer of a list by its mode, else the note, else what its keys
 * do. shown is "lines 3-20 of 40" when not all lines fit, else "".
 */
static void list_foot(char *foot, size_t sz, enum ov_mode mode,
		      const char *verb, const char *shown, const char *note,
		      const struct ov_hook *hook)
{
	const char *zoom = ui.lay.ov_zoom ? "smaller" : "full screen";
	char zoom_key[32];

	zoom_key_name(zoom_key, sizeof(zoom_key));
	if (mode == OV_CONFIRM && *shown)
		snprintf(foot, sz,
			 "Enter: %s  Esc: cancel  up/down: scroll (%s)", verb,
			 shown);
	else if (mode == OV_CONFIRM)
		snprintf(foot, sz, "Enter: %s  Esc: cancel", verb);
	else if (mode == OV_VIEW && *shown)
		snprintf(foot, sz,
			 "PgUp/PgDn: scroll (%s)  %s: %s  other keys: close",
			 shown, zoom_key, zoom);
	else if (mode == OV_VIEW)
		snprintf(foot, sz, "%s: %s  any other key: close", zoom_key,
			 zoom);
	else if (*note)
		snprintf(foot, sz, "%s", note);
	else
		snprintf(foot, sz,
			 "move: up/down keys  Enter: "
			 "choose  %s%sEsc: cancel",
			 hook ? hook->foot : "", hook ? "  " : "");
}

static long list_overlay(const char *title, char *const *lines, size_t n,
			 size_t cur, enum ov_mode mode, const char *verb,
			 line_paint_fn paint, const struct ov_hook *hook)
{
	bool viewer = mode != OV_PICK; /* without a cursor the lines scroll */
	char foot[200], note[160] = "", shown[64];
	int h, w, y0, x0, c, tn;
	size_t top = 0, i;
	long pick;

	if (!n)
		return -1;
	if (cur >= n)
		cur = n - 1;
	open_note(hook, note, sizeof(note));
	for (;;) {
		enum action act;
		int rows;

		/* frame, title, the lines, footer, frame */
		w = COLS - 8 > 100 ? 100 : COLS - 8;
		h = LINES - 4;
		/* o takes the whole screen, for long lines and long commits */
		if (ui.lay.ov_zoom) {
			w = COLS;
			h = LINES;
		}
		/* the title on up to three lines */
		tn = title_height(title, w);
		if ((int)n + 3 + tn < h)
			h = (int)n + 3 + tn;
		if (w < 20 || h < 4 + tn)
			return -1;
		rows = h - 3 - tn;
		y0 = (LINES - h) / 2;
		x0 = (COLS - w) / 2;
		/* a viewer has no cursor, and cur is the first row shown */
		if (viewer) {
			if (n > (size_t)rows && cur > n - (size_t)rows)
				cur = n - (size_t)rows;
			if (n <= (size_t)rows)
				cur = 0;
			top = cur;
		}
		if (cur < top)
			top = cur;
		if (cur >= top + (size_t)rows)
			top = cur - (size_t)rows + 1;
		draw_under();
		for (i = 0; i < (size_t)h; i++)
			fill_line(y0 + (int)i, x0, w);
		draw_title(title, y0 + 1, x0, w);
		for (i = 0; i < (size_t)rows; i++) {
			int y = y0 + 1 + tn + (int)i;
			size_t k = top + i;

			if (k >= n)
				continue;
			if (k == cur && !viewer) {
				attron(A_REVERSE);
				fill_line(y, x0 + 1, w - 2);
			}
			mvaddch(y, x0 + 1, k == cur && !viewer ? '>' : ' ');
			draw_painted(y, x0 + 2, w - 4, lines, n, k, paint);
			attroff(A_REVERSE);
		}
		attron(A_BOLD);
		if (n > (size_t)rows)
			snprintf(shown, sizeof(shown), "lines %zu-%zu of %zu",
				 top + 1, top + (size_t)rows, n);
		else
			*shown = '\0';
		list_foot(foot, sizeof(foot), mode, verb, shown, note, hook);
		puts_at(y0 + h - 2, x0 + 2, w - 4, foot);
		draw_frame(y0, x0, h, w);
		attroff(A_BOLD);
		refresh();
		c = user_key();
		if (c == KEY_RESIZE)
			continue;
		act = list_key(hook, n, c, &pick);
		if (pick >= 0)
			return pick;
		*note = '\0';
		if (act == ACT_ZOOM) {
			ui.lay.ov_zoom = !ui.lay.ov_zoom;
		} else if (act == ACT_DOWN || c == KEY_DOWN) {
			if (cur + 1 < n)
				cur++;
		} else if (act == ACT_UP || c == KEY_UP) {
			if (cur)
				cur--;
		} else if (act == ACT_PAGE_DOWN || c == KEY_NPAGE) {
			cur = cur + (size_t)rows < n ? cur + (size_t)rows :
						       n - 1;
		} else if (act == ACT_PAGE_UP || c == KEY_PPAGE) {
			cur = cur > (size_t)rows ? cur - (size_t)rows : 0;
		} else if (act == ACT_TOP) {
			cur = 0;
		} else if (act == ACT_BOTTOM) {
			cur = n - 1;
		} else if (mode == OV_VIEW || c == 27 || act == ACT_QUIT) {
			/* a text closes on any other key, a list on Esc */
			return -1;
		} else if (hook && c == hook->key) {
			if (run_hook(hook, &cur, n, note, sizeof(note)))
				return OV_AGAIN;
		} else if (c == '\n' || c == '\r' || c == KEY_ENTER) {
			return mode == OV_CONFIRM ? 0 : (long)cur;
		}
	}
}

/* The footer of a picker on the one commit git blame names. */
#define BLAME_NAMED_NOTE \
	"b: git blame names this commit  Enter: choose  Esc: cancel"

struct blame_pick {
	char **ids;
	size_t n;
};

/*
 * b in the f and t pickers blames the lines of the change in the diff of
 * the file shown. With something staged that is all of the file's staged
 * change, since it all goes. Else it is the lines selected in the Unstaged
 * pane, which f and t marked, or the whole file's change from the Files
 * pane. Returns -1 with a message in ui.r->err.
 */
static int blame_suggest(struct blame_count **v, size_t *n, int *total)
{
	struct dpane *dp = staged_any() ? &ui.dp[1] : &ui.dp[0];

	if (ui.path_commit || dp->commit)
		return repo_err(ui.r, "the lines of a commit: not blamed");
	if (!dp->fd || dp->too_big)
		return repo_err(ui.r, "the diff of %s is not loaded",
				ui.path ? ui.path : "the file");
	if (dp != active_dp() || dp == &ui.dp[1])
		sel_clear(dp->fd);
	return blame_change(ui.r, dp->fd, true, v, n, total);
}

/*
 * b moves the cursor to the commit of the list that last touched most of
 * the lines of the change (blame_suggest), and puts what it found in the
 * footer.
 */
static long blame_key(void *ctx, size_t cur, char *note, size_t sz)
{
	const struct blame_pick *bp = ctx;
	struct blame_count *v = NULL;
	size_t n = 0, i, k;
	long res = -1;
	int total = 0;

	if (blame_suggest(&v, &n, &total)) {
		struct strbuf t = STRBUF_INIT;

		keys_subst(&ui.keys,
			   ui.r->err.len ? ui.r->err.buf : "git blame failed",
			   &t, false);
		snprintf(note, sz, "b: %s", t.buf);
		sb_release(&t);
		sb_reset(&ui.r->err);
		return -1;
	}
	for (i = 0; i < n && res < 0; i++)
		for (k = 0; k < bp->n; k++)
			if (!strcmp(bp->ids[k], v[i].id)) {
				res = (long)k;
				break;
			}
	if (res < 0 && n && !strcmp(v[0].id, BLAME_PUBLISHED))
		snprintf(note, sz,
			 "b: the lines come from published history  Enter: "
			 "choose  Esc: cancel");
	else if (res < 0)
		snprintf(note, sz,
			 "b: the lines come from %.7s, not in this "
			 "list",
			 n ? v[0].id : "?");
	else if (n == 1)
		snprintf(note, sz, "%s", BLAME_NAMED_NOTE);
	else
		snprintf(note, sz,
			 "b: %d of %d lines from this commit (they "
			 "come from %zu commits)",
			 v[i - 1].n, total, n);
	blame_counts_free(v, n);
	return res;
}

/*
 * Where the f and t pickers of bp open: on the commit of the list that
 * all the lines come from, true with *k its row and a note saying so.
 * False, quietly, when git blame names none of the list, or several.
 */
static bool blame_start(const struct blame_pick *bp, long *k, char *note,
			size_t sz)
{
	struct blame_count *v = NULL;
	bool found = false;
	size_t n = 0, i;
	int total = 0;

	if (blame_suggest(&v, &n, &total)) {
		sb_reset(&ui.r->err);
		return false;
	}
	for (i = 0; n == 1 && !found && i < bp->n; i++)
		found = !strcmp(bp->ids[i], v[0].id);
	if (found) {
		*k = (long)i - 1;
		snprintf(note, sz, "%s", BLAME_NAMED_NOTE);
	}
	blame_counts_free(v, n);
	return found;
}

/*
 * One of ids chosen from a list of lines ("abc1234 subject"), the cursor
 * on sel when it is listed, else with blame on the commit the lines of
 * the change come from (blame_start). Returns its id, or NULL on Esc.
 */
static char *pick_listed(const char *title, char *const *ids,
			 char *const *lines, size_t n, const char *sel,
			 bool blame)
{
	struct ov_hook hook = hook_of('b', "b: blame", blame_key);
	struct blame_pick bp = { (char **)ids, n };
	char first[96] = "";
	long k = 0;
	size_t i;

	for (i = 0; sel && i < n; i++)
		if (!strcmp(ids[i], sel))
			k = (long)i;
	hook.ctx = &bp;
	/* on the commit the lines come from, where blame names one */
	if (blame && !sel && blame_start(&bp, &k, first, sizeof(first)))
		hook.note = first;
	k = picked(list_overlay(title, lines, n, (size_t)k, OV_PICK, NULL, NULL,
				blame ? &hook : NULL));
	return k >= 0 && (size_t)k < n ? xstrdup(ids[k]) : NULL;
}

/*
 * A commit of rev's history chosen from a list, the cursor on sel (a full
 * id) when it is listed. With blame, b finds the commit of the lines of
 * the change (blame_suggest). Returns its id, or NULL on Esc.
 */
char *pick_commit_sel(const char *title, const char *rev, const char *sel,
		      bool blame)
{
	size_t n = 0, alloc = 0, alloc2 = 0, len, i;
	char **ids = NULL, **lines = NULL, *res;
	struct strbuf out = STRBUF_INIT;
	const char *pos, *end, *l;

	if (repo_recent_commits(ui.r, rev, SERIES_MAX, &out) || !out.len) {
		msg_repo_err();
		sb_release(&out);
		return NULL;
	}
	pos = sb_str(&out);
	end = sb_str(&out) + out.len;
	while ((l = next_line(&pos, end, &len))) {
		const char *sp = memchr(l, ' ', len);

		if (!sp)
			continue;
		ALLOC_GROW(ids, n + 1, alloc);
		ALLOC_GROW(lines, n + 1, alloc2);
		ids[n] = xstrndup(l, (size_t)(sp - l));
		lines[n] = xstrndup(sp + 1, len - (size_t)(sp + 1 - l));
		n++;
	}
	sb_release(&out);
	res = pick_listed(title, ids, lines, n, sel, blame);
	for (i = 0; i < n; i++) {
		free(ids[i]);
		free(lines[i]);
	}
	free(ids);
	free(lines);
	return res;
}

char *pick_series_commit(const char *title)
{
	const struct sview *s = &ui.sv;

	/* HEAD's own series, its end known and all of it loaded */
	if (!s->own || !s->bounded || !s->tip || s->n < s->inrange)
		return pick_commit_sel(title, "HEAD", NULL, true);
	if (!s->inrange) {
		set_msg(true, NO_SERIES_TARGET_MSG);
		return NULL;
	}
	return pick_listed(title, s->ids, s->lines, s->inrange, NULL, true);
}
