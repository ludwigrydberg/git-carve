// SPDX-License-Identifier: MIT
/* Text on the screen, cut and scrolled to fit, and the colours. */
#include "ui/base/text.h"
#include "ui/ui_int.h"
#include "read/linemap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

attr_t role_attr(int role)
{
	if (ui.cfg.color)
		return COLOR_PAIR(role);
	switch (role) {
	case C_WS:
	case C_TITLE:
	case C_STATUS:
		return A_REVERSE;
	case C_TITLE_ACT:
		return A_REVERSE | A_BOLD;
	case C_HUNK:
	case C_FRAME_ACT:
	case C_SEL:
	case C_ERR:
	case C_ID:
		return A_BOLD;
	default:
		return 0;
	}
}

/* Line drawing with ACS, where curses falls back itself, or ASCII if asked. */
chtype line_ch(chtype acs, char ascii)
{
	return ui.cfg.ascii_lines ? (chtype)ascii : acs;
}

/* How text is drawn: where tab stops are, and what gl shows. */
struct text_how {
	int skip;     /* display columns left out, for scrolling */
	int col;      /* the tab grid's column where the text starts */
	size_t trail; /* trailing spaces from this byte on, shown with gl */
	bool ws;      /* gl: a tab and the trailing spaces shown */
};

/* One column with glyph g, or c in a terminal without UTF-8. */
static void put_glyph(int y, int x, const char *g, char c)
{
	if (ui.cfg.utf8)
		mvaddstr(y, x, g);
	else
		mvaddch(y, x, (chtype)c);
}

static int put_text_how(int y, int x, int maxw, const char *s, size_t len,
			const struct text_how *how)
{
	int skip = how->skip, vcol = 0; /* column in the whole line */
	mbstate_t st;
	size_t i = 0;

#define COL (vcol - skip)
#define PUT(ch)                                    \
	do {                                       \
		if (vcol >= skip)                  \
			mvaddch(y, x + COL, (ch)); \
		vcol++;                            \
	} while (0)

	memset(&st, 0, sizeof(st));

	while (i < len && COL < maxw) {
		unsigned char c = (unsigned char)s[i];
		wchar_t wc;
		size_t k;
		int w;

		if (c == '\t') {
			int tw = ui.cfg.tabw, at = (vcol + how->col) % tw;
			int n = tw - (at < 0 ? at + tw : at);

			if (how->ws && vcol >= skip && n--) {
				put_glyph(y, x + COL, "\xe2\x86\x92", '>');
				vcol++;
			}
			while (n-- && COL < maxw)
				PUT(' ');
			i++;
			continue;
		}
		if (c == ' ' && how->ws && i >= how->trail) {
			if (vcol >= skip)
				put_glyph(y, x + COL, "\xc2\xb7", '.');
			vcol++;
			i++;
			continue;
		}
		if (c < 0x20 || c == 0x7f) {
			if (COL + 2 > maxw)
				break;
			PUT('^');
			PUT(c == 0x7f ? '?' : c + 0x40);
			i++;
			continue;
		}
		if (c < 0x80) {
			PUT(c);
			i++;
			continue;
		}
		/*
		 * our own em dashes and ellipses, in a terminal that cannot
		 * show them
		 */
		if (!ui.cfg.utf8 && len - i >= 3 &&
		    (!memcmp(s + i, "\xe2\x80\x94", 3) ||
		     !memcmp(s + i, "\xe2\x80\xa6", 3))) {
			PUT(s[i + 2] == '\x94' ? '-' : '~');
			i += 3;
			continue;
		}
		k = mbrtowc(&wc, s + i, len - i, &st);
		if (k == (size_t)-1 || k == (size_t)-2 || k == 0) {
			memset(&st, 0, sizeof(st));
			PUT('?');
			i++;
			continue;
		}
		w = wcwidth(wc);
		if (w < 0)
			w = 1;
		if (COL + w > maxw)
			break;
		if (vcol >= skip) {
			mvaddnstr(y, x + COL, s + i, (int)k);
			vcol += w;
		} else {
			/* a wide character cut by the left edge */
			while (w--)
				PUT(' ');
		}
		i += k;
	}
#undef PUT
#undef COL
	return vcol > skip ? vcol - skip : 0;
}

int put_text_from(int y, int x, int maxw, const char *s, size_t len, int skip)
{
	const struct text_how how = { skip, 0, len, false };

	return put_text_how(y, x, maxw, s, len, &how);
}

int put_diff_text(int y, int x, int maxw, const char *s, size_t len,
		  const struct diff_text *dt)
{
	const struct text_how how = { dt->skip, dt->col, dt->trail,
				      ui.lay.show_ws };

	return put_text_how(y, x, maxw, s, len, &how);
}

int put_dline(int y, int x, int maxw, const struct dline *d, int skip)
{
	const struct diff_text dt = { skip, 0, text_trailing(d->text, d->len) };

	return put_diff_text(y, x, maxw, d->text, d->len, &dt);
}

size_t text_trailing(const char *s, size_t len)
{
	while (len && (s[len - 1] == ' ' || s[len - 1] == '\t'))
		len--;
	return len;
}

int put_text(int y, int x, int maxw, const char *s, size_t len)
{
	return put_text_from(y, x, maxw, s, len, 0);
}

int puts_at(int y, int x, int maxw, const char *s)
{
	return put_text(y, x, maxw, s, strlen(s));
}

void fill_line(int y, int x, int w)
{
	int i;

	for (i = 0; i < w; i++)
		mvaddch(y, x + i, ' ');
}

int text_col(const char *s, size_t len, size_t n)
{
	mbstate_t st;
	size_t i = 0;
	int col = 0;

	memset(&st, 0, sizeof(st));
	while (i < n && i < len) {
		unsigned char c = (unsigned char)s[i];
		wchar_t wc;
		size_t k;
		int w;

		if (c == '\t') {
			col += ui.cfg.tabw - col % ui.cfg.tabw;
			i++;
		} else if (c < 0x20 || c == 0x7f) {
			col += 2;
			i++;
		} else if (c < 0x80) {
			col++;
			i++;
		} else {
			k = mbrtowc(&wc, s + i, len - i, &st);
			if (k == (size_t)-1 || k == (size_t)-2 || k == 0) {
				memset(&st, 0, sizeof(st));
				col++;
				i++;
				continue;
			}
			w = wcwidth(wc);
			col += w < 0 ? 1 : w;
			i += k;
		}
	}
	return col;
}

static void ws_mark(int y, int x, int maxw, const struct dline *d, size_t a,
		    size_t b, int skip)
{
	int c0 = text_col(d->text, d->len, a) - skip;
	int c1 = text_col(d->text, d->len, b) - skip;

	if (c0 < 0)
		c0 = 0;
	if (c1 > maxw)
		c1 = maxw;
	if (c0 >= c1)
		return;
	/* the characters stay, gl's marks among them */
	mvchgat(y, x + c0, c1 - c0, role_attr(C_WS) & ~A_COLOR,
		(short)PAIR_NUMBER(role_attr(C_WS)), NULL);
}

void draw_ws_errors(int y, int x, int maxw, const struct dline *d, int skip)
{
	size_t end = d->len, i;

	if (ui.cfg.ws_trailing) {
		while (end > 0 &&
		       (d->text[end - 1] == ' ' || d->text[end - 1] == '\t' ||
			d->text[end - 1] == '\r'))
			end--;
		if (end < d->len)
			ws_mark(y, x, maxw, d, end, d->len, skip);
	}
	if (!ui.cfg.ws_space_tab)
		return;
	for (i = 0; i < d->len && (d->text[i] == ' ' || d->text[i] == '\t');
	     i++) {
		size_t j = i;

		if (d->text[i] != ' ')
			continue;
		while (j < d->len && d->text[j] == ' ')
			j++;
		if (j < d->len && d->text[j] == '\t')
			ws_mark(y, x, maxw, d, i, j, skip);
		i = j - 1;
	}
}

const char *more_left(void)
{
	return ui.cfg.utf8 ? "\xe2\x80\xb9" : "<";
}

static const char *more_right(void)
{
	return ui.cfg.utf8 ? "\xe2\x80\xba" : ">";
}

int max_int(int a, int b)
{
	return a > b ? a : b;
}

void mark_more_right(int y, int x, int w, int text_w)
{
	if (w > 1 && text_w > w) {
		attron(A_BOLD);
		puts_at(y, x + w - 1, 1, more_right());
		attroff(A_BOLD);
	}
}

int puts_window(int y, int x, int maxw, const char *s, int start)
{
	size_t len = strlen(s);
	int total;
	int last;

	total = text_col(s, len, len);

	if (maxw <= 0)
		return 0;
	if (total <= maxw || maxw < 3) {
		put_text(y, x, maxw, s, len);
		return 0;
	}
	last = total - (maxw - 1);
	if (start > last)
		start = last;
	if (start <= 0) {
		put_text(y, x, maxw - 1, s, len);
	} else {
		puts_at(y, x, 1, more_left());
		put_text_from(y, x + 1, start == last ? maxw - 1 : maxw - 2, s,
			      len, start);
	}
	if (start < last)
		puts_at(y, x + maxw - 1, 1, more_right());
	return last;
}

/* Past a UTF-8 continuation byte, towards the start with back. */
static size_t char_start(const char *s, size_t i, bool back)
{
	while (i > 0 && ((unsigned char)s[i] & 0xc0) == 0x80)
		i += back ? (size_t)-1 : 1;
	return i;
}

/*
 * A path cut in the middle to fit maxw columns, as file browsers do
 * (Finder, VS Code). Its first directory and its end, the file name, stay,
 * and an ellipsis stands for the rest, as in
 * "Documentation/…/Requirements/". A first directory longer than half the
 * room is cut too.
 */
static void middle_cut(const char *s, int maxw, struct strbuf *out)
{
	const char *ell = ui.cfg.utf8 ? "\xe2\x80\xa6" : "~";
	size_t len = strlen(s), head, tail;
	const char *slash = strchr(s, '/');
	int room = maxw - 1;

	head = slash && slash[1] ? (size_t)(slash - s) + 1 : 0;
	if (!head || (int)head > room / 2)
		head = char_start(s, (size_t)(room / 2), true);
	tail = char_start(s, len - (size_t)(room - (int)head), false);
	for (;;) {
		sb_reset(out);
		sb_add(out, s, head);
		sb_adds(out, ell);
		sb_add(out, s + tail, len - tail);
		if (text_col(out->buf, out->len, out->len) <= maxw ||
		    tail >= len)
			return;
		tail = char_start(s, tail + 1, false);
	}
}

int puts_scrolled(int y, int x, int maxw, const char *s, int off)
{
	size_t len = strlen(s);
	int last;

	last = maxw >= 3 ? text_col(s, len, len) - (maxw - 1) : 0;

	if (last < 0)
		last = 0;
	if (!off && text_col(s, len, len) > maxw && maxw >= 8) {
		struct strbuf m = STRBUF_INIT;

		middle_cut(s, maxw, &m);
		put_text(y, x, maxw, m.buf, m.len);
		sb_release(&m);
		return last;
	}
	puts_window(y, x, maxw, s, last - off);
	return last;
}

void draw_intraline(int y, int x, int maxw, const struct hunk *h, size_t j,
		    int skip, bool cursor)
{
	const struct dline *d = &h->lines[j], *p;
	long k = dline_partner(h, j);
	size_t s, ae, be, e;
	int c0, c1;
	short pair;
	attr_t a;

	if (k < 0)
		return;
	p = &h->lines[k];
	if (!change_span(d->text, d->len, p->text, p->len, &s, &ae, &be))
		return;
	e = ae;
	c0 = text_col(d->text, d->len, s) - skip;
	c1 = text_col(d->text, d->len, e) - skip;
	if (c0 < 0)
		c0 = 0;
	if (c1 > maxw)
		c1 = maxw;
	if (c0 >= c1)
		return;
	if (ui.cfg.color && !cursor) {
		a = A_REVERSE;
		pair = d->op == '+' ? C_ADD : C_DEL;
	} else {
		a = A_BOLD | A_UNDERLINE;
		pair = ui.cfg.color ? (d->op == '+' ? C_ADD : C_DEL) : 0;
	}
	mvchgat(y, x + c0, c1 - c0, a, pair, NULL);
}

size_t text_cols(const char *s)
{
	size_t n = 0;

	for (; *s; s++)
		if (((unsigned char)*s & 0xC0) != 0x80)
			n++;
	return n;
}

/*
 * The colours of each role, as foreground and background. A background of
 * -1 is the terminal's own. The 8 basic colours look as the terminal's
 * theme makes them. The 256 colour set picks softer shades of its own,
 * for a dark terminal background.
 */
static const short colors8[][2] = {
	[C_ADD] = { COLOR_GREEN, -1 },
	[C_DEL] = { COLOR_RED, -1 },
	[C_HUNK] = { COLOR_CYAN, -1 },
	[C_SEL] = { COLOR_BLACK, COLOR_YELLOW },
	[C_TITLE] = { -1, -1 },
	[C_TITLE_ACT] = { COLOR_BLACK, COLOR_CYAN },
	[C_ERR] = { COLOR_RED, -1 },
	[C_DIM] = { COLOR_BLUE, -1 },
	[C_STATUS] = { COLOR_BLACK, COLOR_WHITE },
	[C_WS] = { COLOR_WHITE, COLOR_RED },
	[C_ID] = { COLOR_YELLOW, -1 },
	[C_FRAME] = { -1, -1 },
	[C_FRAME_ACT] = { COLOR_CYAN, -1 },
};

static const short colors256[][2] = {
	[C_ADD] = { 114, -1 },	     [C_DEL] = { 174, -1 },
	[C_HUNK] = { 110, -1 },	     [C_SEL] = { 235, 222 },
	[C_TITLE] = { 252, 238 },    [C_TITLE_ACT] = { 235, 110 },
	[C_ERR] = { 203, -1 },	     [C_DIM] = { 247, -1 },
	[C_STATUS] = { 252, 237 },   [C_WS] = { 255, 131 },
	[C_ID] = { 179, -1 },	     [C_FRAME] = { 240, -1 },
	[C_FRAME_ACT] = { 110, -1 },
};

void init_colors(void)
{
	const char *nc = getenv("NO_COLOR");
	const short (*set)[2] = colors8;
	bool own_bg = true;
	int i;

	/* https://no-color.org, set and not empty */
	ui.cfg.color = has_colors() && !(nc && *nc);
	if (!ui.cfg.color)
		return;
	start_color();
	if (use_default_colors() == ERR)
		own_bg = false;
	if (ui.cfg.colors256 && COLORS >= 256)
		set = colors256;
	for (i = C_ADD; i <= C_FRAME_ACT; i++) {
		short bg = set[i][1];

		if (bg < 0 && !own_bg)
			bg = COLOR_BLACK;
		init_pair((short)i, set[i][0], bg);
	}
}
