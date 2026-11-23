// SPDX-License-Identifier: MIT
/* Terminal handling, prompts and the list overlay. */
#include "ui/term.h"
#include "ui/paint.h"
#include "ui/ui_int.h"
#include "ops/undo.h"
#include "ui/draw.h"
#include "ui/state.h"
#include "ops/absorb.h"
#include "shared/rebase.h"
#include "base/revs.h"
#include "ui/text.h"
#include "ui/frame.h"
#include "ui/msg.h"
#include "ui/nav.h"
#include "read/selection.h"
#include "ui/input.h"
#include "ui/focus.h"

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

bool confirm(const char *question)
{
	struct strbuf q = STRBUF_INIT;
	int c;

	keys_subst(&ui.keys, question, &q, false);
	move(LINES - 1, 0);
	clrtoeol();
	attron(A_BOLD);
	puts_at(LINES - 1, 0, COLS, sb_str(&q));
	sb_release(&q);
	attroff(A_BOLD);
	refresh();
	c = user_key();
	msg_clear();
	return c == 'y' || c == 'Y';
}

/* Show the first pending warning (e.g. "already pushed"). */
void show_warnings(void)
{
	struct strbuf *w = &ui.r->warn;
	struct strbuf t = STRBUF_INIT;

	if (!w->len)
		return;
	keys_subst(&ui.keys, w->buf, &t, false);
	set_warn("%s", t.buf);
	sb_release(&t);
	sb_reset(w);
}

/* Adopt the real terminal size if it differs from what curses thinks. */
static void sync_size(void)
{
	struct winsize ws;

	if (!ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) && ws.ws_row && ws.ws_col &&
	    (ws.ws_row != LINES || ws.ws_col != COLS))
		resizeterm(ws.ws_row, ws.ws_col);
}

/*
 * Ctrl-Z is handled here rather than by ncurses. Its handler restarts the
 * blocked read, and after fg we could not check the terminal size again,
 * since a stopped process gets no SIGWINCH. Ours only sets a flag and,
 * without SA_RESTART, makes getch() return. next_key() then suspends
 * properly.
 */
volatile sig_atomic_t want_stop;

static void on_sigtstp(int sig)
{
	(void)sig;
	want_stop = 1;
}

void set_tstp(bool ours)
{
	struct sigaction sa;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = ours ? on_sigtstp : SIG_DFL;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGTSTP, &sa, NULL);
}

/* Leave curses for a child that needs the terminal. */
void suspend_curses(void)
{
	/* the shell or the child may look at the undo history */
	if (flush_undo())
		repo_warn(ui.r, UNDO_FAILED_MSG, sb_str(&ui.r->err));
	set_tstp(false); /* Ctrl-Z in the child stops us all */
	def_prog_mode();
	endwin();
}

void resume_curses(void)
{
	reset_prog_mode();
	set_tstp(true);
	/* the terminal may have been resized while the child had it */
	sync_size();
	keypad(stdscr, TRUE);
	curs_set(0);
	clearok(stdscr, TRUE);
	refresh();
}

/* The action of key c in an overlay. A prefix (g of gg) reads its sequence. */
enum action overlay_action(int c)
{
	enum action act = key_action(&ui.keys, c);

	if (act == ACT_PREFIX)
		act = key_seq_action(&ui.keys, c, user_key());
	return act;
}

enum ov_mode { OV_PICK, OV_VIEW, OV_CONFIRM };

/*
 * A key of a picker's own, such as b in the commit picker. fn gets the
 * cursor and returns the new one, or -1 when it stays, with a line for the
 * footer in note.
 */
struct ov_hook {
	int key;
	const char *foot; /* what the footer says it does */
	long (*fn)(void *ctx, size_t cur, char *note, size_t sz);
	void *ctx;
};

static long list_overlay(const char *title, char *const *lines, size_t n,
			 size_t cur, enum ov_mode mode, const char *verb,
			 line_paint_fn paint, const struct ov_hook *hook);

long pick_list(const char *title, char *const *lines, size_t n, size_t cur,
	       line_paint_fn paint)
{
	return list_overlay(title, lines, n, cur, OV_PICK, NULL, paint, NULL);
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
	return list_overlay(title, lines, n, 0, OV_CONFIRM, verb, paint,
			    NULL) == 0;
}

/* The frame of an overlay (the help's): lines, or ASCII where there are none. */
void draw_frame(int y0, int x0, int h, int w)
{
	int i;

	mvaddch(y0, x0, line_ch(ACS_ULCORNER, '+'));
	mvaddch(y0, x0 + w - 1, line_ch(ACS_URCORNER, '+'));
	mvaddch(y0 + h - 1, x0, line_ch(ACS_LLCORNER, '+'));
	mvaddch(y0 + h - 1, x0 + w - 1, line_ch(ACS_LRCORNER, '+'));
	for (i = 1; i < w - 1; i++) {
		mvaddch(y0, x0 + i, line_ch(ACS_HLINE, '-'));
		mvaddch(y0 + h - 1, x0 + i, line_ch(ACS_HLINE, '-'));
	}
	for (i = 1; i < h - 1; i++) {
		mvaddch(y0 + i, x0, line_ch(ACS_VLINE, '|'));
		mvaddch(y0 + i, x0 + w - 1, line_ch(ACS_VLINE, '|'));
	}
}

/*
 * A list overlay, moved through with the movement keys, where Enter
 * chooses. Returns the chosen index, or -1 when cancelled (Esc, quit) or
 * the screen is too small.
 */
static long list_overlay(const char *title, char *const *lines, size_t n,
			 size_t cur, enum ov_mode mode, const char *verb,
			 line_paint_fn paint, const struct ov_hook *hook)
{
	bool viewer = mode != OV_PICK; /* without a cursor the lines scroll */
	char foot[200], note[160] = "", zoom_key[32];
	int h, w, y0, x0, c;
	size_t top = 0, i;

	if (!n)
		return -1;
	{
		struct strbuf zk = STRBUF_INIT;

		/* the zoom key as bound ("o") */
		keys_subst(&ui.keys, "{zoom}", &zk, false);
		snprintf(zoom_key, sizeof(zoom_key), "%s", sb_str(&zk));
		sb_release(&zk);
	}
	if (cur >= n)
		cur = n - 1;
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
		if ((int)n + 4 < h)
			h = (int)n + 4;
		if (w < 20 || h < 5)
			return -1;
		rows = h - 4;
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
		attron(A_BOLD);
		puts_keys(y0 + 1, x0 + 2, w - 4, title);
		attroff(A_BOLD);
		for (i = 0; i < (size_t)rows; i++) {
			int y = y0 + 2 + (int)i;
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
		if (mode == OV_CONFIRM && n > (size_t)rows)
			snprintf(foot, sizeof(foot),
				 "Enter: %s  Esc: cancel  "
				 "up/down: scroll (lines %zu-%zu of %zu)",
				 verb, top + 1, top + (size_t)rows, n);
		else if (mode == OV_CONFIRM)
			snprintf(foot, sizeof(foot), "Enter: %s  Esc: cancel",
				 verb);
		else if (mode == OV_VIEW && n > (size_t)rows)
			snprintf(foot, sizeof(foot),
				 "PgUp/PgDn: scroll (lines "
				 "%zu-%zu of %zu)  %s: %s  other keys: close",
				 top + 1, top + (size_t)rows, n, zoom_key,
				 ui.lay.ov_zoom ? "smaller" : "full screen");
		else if (mode == OV_VIEW)
			snprintf(foot, sizeof(foot),
				 "%s: %s  any other key: close", zoom_key,
				 ui.lay.ov_zoom ? "smaller" : "full screen");
		else if (*note)
			snprintf(foot, sizeof(foot), "%s", note);
		else
			snprintf(foot, sizeof(foot),
				 "move: up/down keys  Enter: "
				 "choose  %s%sEsc: cancel",
				 hook ? hook->foot : "", hook ? "  " : "");
		puts_at(y0 + h - 2, x0 + 2, w - 4, foot);
		draw_frame(y0, x0, h, w);
		attroff(A_BOLD);
		refresh();
		c = user_key();
		if (c == KEY_RESIZE)
			continue;
		act = overlay_action(c);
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
			long k = hook->fn(hook->ctx, cur, note, sizeof(note));

			if (k >= 0 && (size_t)k < n)
				cur = (size_t)k;
		} else if (c == '\n' || c == '\r' || c == KEY_ENTER) {
			return mode == OV_CONFIRM ? 0 : (long)cur;
		}
	}
}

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
	return blame_change(ui.r, dp->fd, v, n, total);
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
	if (res < 0)
		snprintf(note, sz,
			 "b: the lines come from %.7s, not in this "
			 "list",
			 n ? v[0].id : "?");
	else if (n == 1)
		snprintf(note, sz, "b: %s from this commit",
			 total == 1 ? "the line comes" : "the lines come");
	else
		snprintf(note, sz,
			 "b: %d of %d lines from this commit (they "
			 "come from %zu commits)",
			 v[i - 1].n, total, n);
	blame_counts_free(v, n);
	return res;
}

/*
 * A commit of rev's history chosen from a list, the cursor on sel (a full
 * id) when it is listed. With blame, b finds the commit of the lines of
 * the change (blame_suggest). Returns its id, or NULL on Esc.
 */
char *pick_commit_sel(const char *title, const char *rev, const char *sel,
		      bool blame)
{
	char **ids = NULL, **lines = NULL, *res = NULL;
	size_t n = 0, alloc = 0, alloc2 = 0, len, i;
	struct strbuf out = STRBUF_INIT;
	const char *pos, *end, *l;
	struct blame_pick bp;
	struct ov_hook hook = { 'b', "b: blame", blame_key, &bp };
	long k;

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
	for (i = 0, k = 0; sel && i < n; i++)
		if (!strcmp(ids[i], sel))
			k = (long)i;
	bp.ids = ids;
	bp.n = n;
	k = list_overlay(title, lines, n, (size_t)k, OV_PICK, NULL, NULL,
			 blame ? &hook : NULL);
	if (k >= 0 && (size_t)k < n)
		res = xstrdup(ids[k]);
	for (i = 0; i < n; i++) {
		free(ids[i]);
		free(lines[i]);
	}
	free(ids);
	free(lines);
	return res;
}
