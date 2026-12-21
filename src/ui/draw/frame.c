// SPDX-License-Identifier: MIT
/* The header, the frames of the panes and the status line. */
#include "ui/draw/frame.h"
#include "ui/ui_int.h"
#include "ui/view/sview.h"
#include "ui/base/text.h"
#include "ui/draw/diffpane.h"
#include "ui/view/focus.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* The corners and lines of a frame, as frame_ch draws them. */
enum { F_UL, F_UR, F_LL, F_LR, F_H, F_V };

void draw_header(int w)
{
	const char *h = ui.head, *b = strstr(h, "  "), *id;
	int x = 1;

	if (w < 1)
		return;
	if (!b) {
		attron(A_BOLD);
		puts_at(0, x, w, h);
		attroff(A_BOLD);
		return;
	}
	attron(A_BOLD);
	x += put_text(0, x, w, h, (size_t)(b - h));
	attroff(A_BOLD);
	b += 2;
	id = strstr(b, "  ");
	x += put_text(0, x, w - x + 1, "  ", 2);
	attron(role_attr(C_ADD) | A_BOLD);
	x += put_text(0, x, w - x + 1, b, id ? (size_t)(id - b) : strlen(b));
	attroff(role_attr(C_ADD) | A_BOLD);
	if (!id)
		return;
	id += 2;
	x += put_text(0, x, w - x + 1, "  ", 2);
	attron(role_attr(C_ID));
	x += put_text(0, x, w - x + 1, id, strcspn(id, " "));
	attroff(role_attr(C_ID));
	id += strcspn(id, " ");
	if (x <= w)
		puts_at(0, x, w - x + 1, id);
}

const char *shown_label(void)
{
	static char buf[48];
	char l[32];

	if (!ui.ccommit)
		return "work tree";
	sv_label(ui.cpos, l, sizeof(l));
	snprintf(buf, sizeof(buf), "%s%s", l,
		 ui.cpos && ui.sv.own ? " below HEAD" : "");
	return buf;
}

const char *commit_title(void)
{
	static char buf[48];
	char l[32];

	sv_label(ui.cpos, l, sizeof(l));
	snprintf(buf, sizeof(buf), "Commit %s", l);
	return buf;
}

/*
 * One character of a frame. Heavy lines need a UTF-8 terminal, and
 * elsewhere the active pane has thin lines in bold like the others.
 */
static void frame_ch(int y, int x, int part, bool heavy)
{
	static const char thin[] = "++++-|", thick[] = "####=#";
	const cchar_t *wc;

	if (ui.cfg.ascii_lines) {
		mvaddch(y, x, (chtype)(heavy ? thick : thin)[part]);
		return;
	}
	heavy = heavy && ui.cfg.utf8;
	switch (part) {
	case F_UL:
		wc = heavy ? WACS_T_ULCORNER : WACS_ULCORNER;
		break;
	case F_UR:
		wc = heavy ? WACS_T_URCORNER : WACS_URCORNER;
		break;
	case F_LL:
		wc = heavy ? WACS_T_LLCORNER : WACS_LLCORNER;
		break;
	case F_LR:
		wc = heavy ? WACS_T_LRCORNER : WACS_LRCORNER;
		break;
	case F_H:
		wc = heavy ? WACS_T_HLINE : WACS_HLINE;
		break;
	default:
		wc = heavy ? WACS_T_VLINE : WACS_VLINE;
		break;
	}
	mvadd_wch(y, x, wc);
}

/* What a pane is called where Tab is about to go. */
static const char *pane_name(int pane)
{
	switch (pane) {
	case P_SERIES:
		return "Series";
	case P_FILES:
		return "Files";
	case P_MESSAGE:
		return "Message";
	case P_UNSTAGED:
		return ui.dp[0].commit ? "Commit" :
		       ui.lay.one      ? "Diff" :
					 "Unstaged";
	default:
		return ui.lay.one ? "Diff" : "Staged";
	}
}

/* The key that goes to pane (1 to 4), "" when it has none or a long one. */
static const char *pane_key(int pane)
{
	enum action act = pane == P_SERIES  ? ACT_PANE_SERIES :
			  pane == P_MESSAGE ? ACT_PANE_MESSAGE :
			  pane == P_FILES   ? ACT_PANE_FILES :
					      ACT_PANE_DIFF;
	int k = keymap_first(&ui.keys, act);
	const char *l = k >= 0 ? key_label(k) : "";

	return strlen(l) <= 3 ? l : "";
}

void draw_pane_frame(int pane, const char *label, const char *path)
{
	char title[1024];
	const char *t = title;

	snprintf(title, sizeof(title), "%s%s%s", label, path ? ": " : "",
		 path ? path : "");
	draw_pane_frame_fit(pane, &t, 1);
}

/* The bytes of the first characters of s that take at most cols. */
static int prefix_fits(const char *s, int len, int cols)
{
	int b, best = 0;

	for (b = 0; b <= len; b++) {
		if (b < len && ((unsigned char)s[b] & 0xc0) == 0x80)
			continue;
		if (text_col(s, (size_t)len, (size_t)b) > cols)
			break;
		best = b;
	}
	return best;
}

/*
 * " t " in buf. Where it is wider than room and has a tab, the text
 * before the tab is cut with a mark to leave room for the rest.
 */
static void title_of(char *buf, size_t size, const char *t, int room)
{
	const char *tab = strchr(t, '\t');
	int keep, hw;

	if (!tab) {
		snprintf(buf, size, " %s ", t);
		return;
	}
	snprintf(buf, size, " %.*s%s ", (int)(tab - t), t, tab + 1);
	keep = (int)text_cols(tab + 1) + 3;
	if ((int)text_cols(buf) <= room || room - keep < 4)
		return;
	hw = prefix_fits(t, (int)(tab - t), room - keep);
	snprintf(buf, size, " %.*s%s%s ", hw, t, more_right(), tab + 1);
}

void draw_pane_frame_fit(int pane, const char *const *titles, int n)
{
	const struct box *b = &ui.lay.box[pane];
	bool active = ui.active == pane;
	attr_t line = role_attr(active ? C_FRAME_ACT : C_FRAME) |
		      (active ? A_BOLD : 0);
	char title[1024], next[64] = "";
	int i, room, tw, nw = 0, k, kw;
	const char *key;

	if (b->h < 1 || b->w < 4)
		return;
	key = pane_key(pane);
	attron(line);
	/* a pane of one row is its title line alone */
	frame_ch(b->y, b->x, b->h > 1 ? F_UL : F_H, active);
	frame_ch(b->y, b->x + b->w - 1, b->h > 1 ? F_UR : F_H, active);
	for (i = 1; i < b->w - 1; i++)
		frame_ch(b->y, b->x + i, F_H, active);
	for (i = 0; b->h > 1 && i < b->w; i++)
		frame_ch(b->y + b->h - 1, b->x + i,
			 i == 0	       ? F_LL :
			 i == b->w - 1 ? F_LR :
					 F_H,
			 active);
	for (i = 1; i < b->h - 1; i++) {
		frame_ch(b->y + i, b->x, F_V, active);
		frame_ch(b->y + i, b->x + b->w - 1, F_V, active);
	}
	k = keymap_first(&ui.keys, ACT_NEXT_PANE);
	if (active && k >= 0 && pane_after(pane, 1) != pane)
		snprintf(next, sizeof(next), " %s %s %s ", key_label(k),
			 ui.cfg.utf8 ? "\xe2\x86\x92" : "->",
			 pane_name(pane_after(pane, 1)));
	/* the key of the pane, dim before its title */
	kw = *key ? (int)strlen(key) + 1 : 0;
	room = b->w - 4 - kw;
	if (kw && room > 8) {
		attroff(line);
		attron(A_DIM);
		puts_at(b->y, b->x + 2, kw, " ");
		puts_at(b->y, b->x + 3, kw - 1, key);
		attroff(A_DIM);
		attron(line);
	} else {
		room += kw;
		kw = 0;
	}
	/* the longest title that fits, else the shortest cut */
	*title = '\0';
	for (i = 0; i < n; i++) {
		title_of(title, sizeof(title), titles[i], room);
		if ((int)text_cols(title) <= room)
			break;
	}
	tw = (int)text_cols(title);
	if (*next)
		nw = (int)text_cols(next);
	/* the title first, and where Tab goes only when both fit */
	if (tw + nw + 1 > room)
		nw = 0;
	if (nw)
		puts_at(b->y, b->x + b->w - 2 - nw, nw, next);
	attroff(line);
	attron(active ? role_attr(C_TITLE_ACT) | A_BOLD : role_attr(C_TITLE));
	puts_at(b->y, b->x + 2 + kw, room - (nw ? nw + 1 : 0), title);
	attroff(role_attr(C_TITLE_ACT) | role_attr(C_TITLE) | A_BOLD);
}

void draw_scroll_thumb(int pane, size_t top, size_t shown, size_t total)
{
	attr_t a = role_attr(ui.active == pane ? C_FRAME_ACT : C_FRAME) |
		   A_REVERSE;
	const struct box *b = &ui.lay.box[pane];
	int track = b->h - 2, len, at, i;

	if (track < 1 || total <= shown)
		return;
	len = (int)((size_t)track * shown / total);
	if (len < 1)
		len = 1;
	if (top + shown >= total)
		at = track - len;
	else
		at = (int)((size_t)(track - len) * top / (total - shown));
	attron(a);
	for (i = 0; i < len; i++)
		mvaddch(b->y + 1 + at + i, b->x + b->w - 1, ' ');
	attroff(a);
}

/* A key of the bar, and what it does where the focus is. */
struct bar_key {
	enum action a;
	const char *what;
};

#define BAR_END                \
	{ ACT_HELP, "keys" },  \
	{                      \
		ACT_NONE, NULL \
	}

/*
 * Series on the work tree, and on a commit. From the work tree row a key
 * takes all changes of the file, so the bar says how to choose lines.
 */
static const struct bar_key bar_tree[] = { { ACT_PANE_DIFF, "select lines" },
					   { ACT_PANE_FILES, "files" },
					   { ACT_COMMIT, "commit" },
					   { ACT_UNDO, "undo" },
					   BAR_END };
static const struct bar_key bar_commit[] = {
	{ ACT_STAGE_FILE, "files" }, { ACT_REWORD, "reword" },
	{ ACT_SPLIT, "split" },	     { ACT_OPEN_WHOLE, "open" },
	{ ACT_UNDO, "undo" },	     BAR_END
};
/* the diffs: unstaged and staged lines, and the lines of a commit */
static const struct bar_key bar_unstaged[] = {
	{ ACT_STAGE, "stage line" }, { ACT_MARK_PAIR, "pair" },
	{ ACT_RANGE, "range" },	     { ACT_FIXUP, "move" },
	{ ACT_UNDO, "undo" },	     BAR_END
};
static const struct bar_key bar_staged[] = { { ACT_STAGE, "unstage line" },
					     { ACT_RANGE, "range" },
					     { ACT_FIXUP, "move" },
					     { ACT_UNDO, "undo" },
					     BAR_END };
static const struct bar_key bar_lines[] = {
	{ ACT_STAGE, "take out" }, { ACT_RANGE, "range" },
	{ ACT_FIXUP, "move" },	   { ACT_DISCARD, "drop" },
	{ ACT_UNDO, "undo" },	   BAR_END
};
/* Files: unstaged and staged files, and the files of a commit */
static const struct bar_key bar_files[] = { { ACT_STAGE_FILE, "stage file" },
					    { ACT_DISCARD, "discard file" },
					    { ACT_PANE_DIFF, "diff" },
					    { ACT_UNDO, "undo" },
					    BAR_END };
static const struct bar_key bar_sfiles[] = { { ACT_STAGE_FILE, "unstage file" },
					     { ACT_PANE_DIFF, "diff" },
					     { ACT_UNDO, "undo" },
					     BAR_END };
/* a section's row: Enter takes all its files */
static const struct bar_key bar_all[] = { { ACT_STAGE_FILE, "stage all" },
					  { ACT_PANE_DIFF, "diff" },
					  { ACT_UNDO, "undo" },
					  BAR_END };
static const struct bar_key bar_sall[] = { { ACT_STAGE_FILE, "unstage all" },
					   { ACT_PANE_DIFF, "diff" },
					   { ACT_UNDO, "undo" },
					   BAR_END };
static const struct bar_key bar_cfiles[] = { { ACT_STAGE_FILE, "take out" },
					     { ACT_PANE_DIFF, "diff" },
					     { ACT_FIXUP, "move" },
					     { ACT_UNDO, "undo" },
					     BAR_END };
/* the message of the work tree, and of a commit */
static const struct bar_key bar_msg[] = { { ACT_EDIT, "edit" },
					  { ACT_COMMIT, "commit" },
					  { ACT_UNDO, "undo" },
					  BAR_END };
static const struct bar_key bar_cmsg[] = { { ACT_REWORD, "reword" },
					   { ACT_UNDO, "undo" },
					   BAR_END };

/* placing a commit (move-commit): the keys that move it */
static const struct bar_key bar_place[] = { { ACT_STAGE_FILE, "preview" },
					    { ACT_CLEAR, "cancel" },
					    { ACT_DOWN, "move down" },
					    { ACT_UP, "move up" },
					    { ACT_NONE, NULL } };

/* The keys of the bar for the pane in focus and what it shows. */
static const struct bar_key *bar_keys(void)
{
	bool commit = ui.ccommit != NULL;
	const struct fitem *it;

	if (ui.place.on)
		return bar_place;
	switch (ui.active) {
	case P_SERIES:
		return commit ? bar_commit : bar_tree;
	case P_MESSAGE:
		return commit ? bar_cmsg : bar_msg;
	case P_FILES:
		if (commit)
			return bar_cfiles;
		if (ui.fcur >= ui.nitems)
			return bar_files;
		it = &ui.items[ui.fcur];
		if (it->header)
			return it->sec == SEC_STAGED ? bar_sall : bar_all;
		return it->sec == SEC_STAGED ? bar_sfiles : bar_files;
	case P_STAGED:
		return bar_staged;
	default:
		return commit ? bar_lines : bar_unstaged;
	}
}

/*
 * The keys of the pane in focus, as many whole ones as fit in maxw
 * columns with ? for all keys after them: the last ones go first, and ?
 * always stays.
 */
static void bar_text(char *buf, size_t size, size_t maxw)
{
	char key[32], one[64], help[48] = "";
	size_t len = 0, w, hw = 0;
	const struct bar_key *k;

	buf[0] = '\0';
	if (keymap_key(&ui.keys, ACT_HELP, key, sizeof(key))) {
		snprintf(help, sizeof(help), "%s: keys", key);
		hw = text_cols(help);
	}
	for (k = bar_keys(); k->what; k++) {
		/* an unbound action has no key to show, gm only on a pair */
		if (k->a == ACT_HELP ||
		    !keymap_key(&ui.keys, k->a, key, sizeof(key)) ||
		    (k->a == ACT_MARK_PAIR && !cursor_has_pair()))
			continue;
		w = (size_t)snprintf(one, sizeof(one), "%s%s: %s",
				     len ? "  " : "", key, k->what);
		if (text_cols(buf) + text_cols(one) + (hw ? hw + 2 : 0) >
			    maxw ||
		    len + w + sizeof(help) + 2 >= size)
			break;
		memcpy(buf + len, one, w + 1);
		len += w;
	}
	/* ? stays, the way to all the other keys */
	if (hw)
		snprintf(buf + len, size - len, "%s%s", len ? "  " : "", help);
}

void status_hint(char *buf, size_t size)
{
	bar_text(buf, size, COLS > 2 ? (size_t)COLS - 2 : 0);
}

/*
 * Whether the Series pane, beside the diffs, cuts a subject of subj
 * columns (a row has the mark, the label and the id before it).
 */
static bool series_cuts(size_t subj)
{
	const struct box *b = &ui.lay.box[P_SERIES];

	return !ui.lay.stacked && b->w > 0 && subj + 16 > (size_t)b->w;
}

void status_text(int w, struct strbuf *out)
{
	const struct status_line *s = &ui.st;
	size_t fixed, room, subj, k;
	const char *p, *bar = s->keys;
	char focus[160];

	/*
	 * for a commit shown, the keys of the pane in focus, in the room
	 * its label, what is wrong with it, its id and some of its subject
	 * leave
	 */
	if (s->optional_keys) {
		struct strbuf info = STRBUF_INIT;
		size_t used;

		keys_subst(&ui.keys, s->info, &info, false);
		subj = text_cols(s->subject);
		/* the whole subject where the Series pane cuts it */
		if (subj > SUBJECT_MIN && !series_cuts(subj))
			subj = SUBJECT_MIN;
		used = text_cols(s->head) + 2 +
		       (info.len ? 3 + text_cols(info.buf) : 0) +
		       (*s->id ? 3 + strlen(s->id) + 3 + subj : 0);
		bar_text(focus, sizeof(focus),
			 w > 0 && (size_t)w > used ? (size_t)w - used : 0);
		sb_release(&info);
		bar = focus;
	}

	sb_adds(out, s->head);
	/* the keys first, the subject shortened to fit after them */
	if (*bar) {
		sb_adds(out, "  ");
		keys_subst(&ui.keys, bar, out, false);
	}
	if (*s->info) {
		sb_adds(out, " \xe2\x80\x94 ");
		keys_subst(&ui.keys, s->info, out, false);
	}
	if (!*s->id)
		return;
	/* the dash, the id and the quotes around the subject */
	fixed = text_cols(sb_str(out)) + 3 + strlen(s->id) + 3;
	room = w > 0 && (size_t)w > fixed ? (size_t)w - fixed : 0;
	subj = text_cols(s->subject);
	if (subj <= room) {
		sb_addf(out, " \xe2\x80\x94 %s \"%s\"", s->id, s->subject);
		return;
	}
	if (room < 8) {
		/* no room for a useful part of the subject */
		if (text_cols(sb_str(out)) + 3 + strlen(s->id) <= (size_t)w)
			sb_addf(out, " \xe2\x80\x94 %s", s->id);
		return;
	}
	/* room minus one columns of the subject, then an ellipsis */
	for (p = s->subject, k = 0; *p; p++) {
		if (((unsigned char)*p & 0xC0) != 0x80 && ++k > room - 1)
			break;
	}
	sb_addf(out, " \xe2\x80\x94 %s \"%.*s\xe2\x80\xa6\"", s->id,
		(int)(p - s->subject), s->subject);
}

void puts_keys(int y, int x, int w, const char *s)
{
	struct strbuf t = STRBUF_INIT;

	keys_subst(&ui.keys, s, &t, false);
	puts_at(y, x, w, sb_str(&t));
	sb_release(&t);
}

bool split_hint(char *buf, size_t size)
{
	char l[32];

	if (ui.split.active)
		return false;
	if (ui.series.op != OP_NONE && !ui.rebase_stop)
		return false;
	if (ui.rebase_stop || !ui.ccommit || ui.cpos >= ui.sv.n) {
		snprintf(buf, size, "`{split}` to split HEAD");
		return true;
	}
	if (!ui.sv.own)
		return false;
	/* browsing, the commit shown */
	sv_label(ui.cpos, l, sizeof(l));
	snprintf(buf, size, "`{split}` to split %s", l);
	return true;
}

bool too_small(void)
{
	return COLS < MIN_COLS || LINES < MIN_LINES;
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
