// SPDX-License-Identifier: MIT
/*
 * A prefix key such as g: its second key, with a hint on the message line
 * while it is awaited, and after ? a list of the keys that follow it in
 * the pane in focus to choose from.
 */
#include "ui/actions/prefix.h"
#include "ui/actions/help.h"
#include "ui/actions/overlay.h"
#include "ui/base/input.h"
#include "ui/base/msg.h"
#include "ui/base/text.h"
#include "ui/draw/draw.h"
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

/*
 * The keys after first that do something in this pane, in order: a row
 * "gt  what it does" for each in rows and its second key in codes.
 * Returns how many.
 */
static size_t menu_rows(int first, struct argv *rows, int *codes)
{
	int order[KEYSEQ_SIZE], n = 0, i, j, keyw = 0;
	struct strbuf row = STRBUF_INIT;
	struct argv what = ARGV_INIT;
	size_t m = 0;
	char seq[32];

	for (i = 1; i < KEYSEQ_SIZE; i++) {
		for (j = n; j > 0 && menu_order(order[j - 1], i) > 0; j--)
			order[j] = order[j - 1];
		order[j] = i;
		n++;
	}
	for (i = 0; i < n; i++) {
		enum action a = key_seq_action(&ui.keys, first, order[i]);
		const char *brief = a ? help_brief_here(a) : NULL;

		if (brief) {
			codes[m++] = order[i];
			argv_push(&what, brief);
		}
	}
	/* key_label gives one buffer for every call */
	snprintf(seq, sizeof(seq), "%s", key_label(first));
	keyw = (int)strlen(seq) + 1;
	for (i = 0; i < (int)m; i++) {
		sb_reset(&row);
		sb_addf(&row, "%s%-*s  %s", seq, keyw - (int)strlen(seq),
			key_label(codes[i]), what.v[i]);
		argv_push(rows, row.buf);
	}
	sb_release(&row);
	argv_clear(&what);
	return m;
}

/* Whether ? after first opens the list here: no action of its own, rows. */
static bool menu_offered(int first)
{
	struct argv rows = ARGV_INIT;
	int codes[KEYSEQ_SIZE];
	size_t n;

	if (key_seq_action(&ui.keys, first, '?') != ACT_NONE)
		return false;
	n = menu_rows(first, &rows, codes);
	argv_clear(&rows);
	return n > 0;
}

/* The message line while the key after first is awaited. */
static void hint(int first, struct strbuf *out)
{
	const char *ell = ui.cfg.utf8 ? "\xe2\x80\xa6" : "...";
	bool menu = menu_offered(first);
	char pre[16];

	snprintf(pre, sizeof(pre), "%s%s", key_label(first), ell);
	sb_addf(out, "%s  Choose an action   %sEsc Cancel", pre,
		menu ? "? Show commands   " : "");
	if ((int)text_cols(out->buf) < COLS)
		return;
	sb_reset(out);
	sb_addf(out, "%s  %sEsc cancel", pre, menu ? "? commands   " : "");
}

int prefix_key(int first)
{
	struct strbuf h = STRBUF_INIT;
	int c = key_waiting();

	/* typed on at once, as ga in one write: no hint drawn */
	if (c != ERR && c != KEY_RESIZE)
		return c;
	do {
		sb_reset(&h);
		hint(first, &h);
		set_msg(false, "%s", h.buf);
		draw_under();
		refresh();
		c = user_key();
	} while (c == KEY_RESIZE);
	set_msg(false, "%s", "");
	sb_release(&h);
	return c;
}

enum action prefix_menu(int first)
{
	struct argv rows = ARGV_INIT;
	char title[96], foot[32];
	enum action a = ACT_NONE;
	int codes[KEYSEQ_SIZE];
	size_t n;
	long k;

	n = menu_rows(first, &rows, codes);
	snprintf(title, sizeof(title), "%s after %s", help_pane_name(),
		 key_label(first));
	snprintf(foot, sizeof(foot), "key after %s: run it", key_label(first));
	if (!n)
		set_miss("nothing follows %s here", key_label(first));
	else if ((k = pick_keyed(title, foot, rows.v, n, codes)) >= 0)
		a = key_seq_action(&ui.keys, first, codes[k]);
	argv_clear(&rows);
	return a;
}
