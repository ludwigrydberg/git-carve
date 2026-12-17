// SPDX-License-Identifier: MIT
/*
 * The menu after a prefix key such as g: the keys that follow it in the
 * pane in focus and what each does, over the held screen. A key it does
 * not list still runs its action.
 */
#include "ui/actions/prefix.h"
#include "ui/actions/help.h"
#include "ui/base/input.h"
#include "ui/base/msg.h"
#include "ui/base/text.h"
#include "ui/draw/draw.h"
#include "ui/draw/frame.h"
#include "ui/ui_int.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* By letter, gs before gS, then the other keys by code. */
static int menu_order(int a, int b)
{
	int la = isalpha(a) ? tolower(a) : a, lb = isalpha(b) ? tolower(b) : b;

	if (la != lb)
		return la - lb;
	return b - a;
}

/* "gt", then what it does, for each key after first used in this pane. */
static void menu_rows(int first, struct argv *keys, struct argv *what)
{
	int order[KEYSEQ_SIZE], n = 0, i, j;
	char seq[32];
	size_t len;

	for (i = 1; i < KEYSEQ_SIZE; i++) {
		for (j = n; j > 0 && menu_order(order[j - 1], i) > 0; j--)
			order[j] = order[j - 1];
		order[j] = i;
		n++;
	}
	/* key_label gives one buffer for every call */
	len = (size_t)snprintf(seq, sizeof(seq), "%s", key_label(first));
	for (i = 0; i < n && len < sizeof(seq); i++) {
		int k = order[i];
		enum action a = key_seq_action(&ui.keys, first, k);
		const char *brief = a ? help_brief_here(a) : NULL;

		if (!brief)
			continue;
		snprintf(seq + len, sizeof(seq) - len, "%s", key_label(k));
		argv_push(keys, seq);
		argv_push(what, brief);
	}
}

/* The menu in the bottom left corner, false where it does not fit. */
static bool draw_menu(int first, const char *title)
{
	struct argv keys = ARGV_INIT, what = ARGV_INIT;
	const char *foot = "Esc: close";
	int w, h, y0, keyw = 0, i;
	bool fits;

	menu_rows(first, &keys, &what);
	w = (int)text_cols(title) + 4;
	for (i = 0; i < (int)keys.n; i++)
		if ((int)text_cols(keys.v[i]) > keyw)
			keyw = (int)text_cols(keys.v[i]);
	for (i = 0; i < (int)keys.n; i++)
		if (keyw + 2 + (int)text_cols(what.v[i]) + 4 > w)
			w = keyw + 2 + (int)text_cols(what.v[i]) + 4;
	if (w > COLS)
		w = COLS;
	/* frame, title, the rows, the footer, frame */
	h = (int)keys.n + 4;
	y0 = LINES - 2 - h;
	fits = keys.n && y0 >= 0 && w >= keyw + 16;
	for (i = 0; fits && i < h; i++)
		fill_line(y0 + i, 0, w);
	if (fits) {
		attron(A_BOLD);
		puts_at(y0 + 1, 2, w - 4, title);
		puts_at(y0 + h - 2, 2, w - 4, foot);
		attroff(A_BOLD);
	}
	for (i = 0; fits && i < (int)keys.n; i++) {
		attron(A_BOLD);
		puts_at(y0 + 2 + i, 2, keyw, keys.v[i]);
		attroff(A_BOLD);
		puts_at(y0 + 2 + i, 2 + keyw + 2, w - keyw - 6, what.v[i]);
	}
	if (fits) {
		attron(A_BOLD);
		draw_frame(y0, 0, h, w);
		attroff(A_BOLD);
	}
	argv_clear(&keys);
	argv_clear(&what);
	return fits;
}

int prefix_key(int first)
{
	struct strbuf hint = STRBUF_INIT;
	char title[96];
	int c;

	snprintf(title, sizeof(title), "%s after %s", help_pane_name(),
		 key_label(first));
	keymap_seq_hint(&ui.keys, first, &hint);
	for (;;) {
		/* the line where the menu does not fit, under it */
		set_msg(false, "%s", hint.buf);
		draw_under();
		if (draw_menu(first, title)) {
			move(LINES - 1, 0);
			clrtoeol();
		}
		refresh();
		c = user_key();
		if (c != KEY_RESIZE)
			break;
	}
	set_msg(false, "%s", "");
	sb_release(&hint);
	return c;
}
