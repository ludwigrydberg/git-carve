// SPDX-License-Identifier: MIT
/* The dialog of a question before a rewrite or a loss of work. */
#include "ui/actions/confirm.h"
#include "ops/ask.h"
#include "ui/base/guard.h"
#include "ui/base/input.h"
#include "ui/base/msg.h"
#include "ui/draw/dialog.h"
#include "ui/draw/draw.h"

#include <stdio.h>
#include <string.h>

/* The answer keys of a confirmation, and where they do not fit. */
#define CONFIRM_FOOT "y Confirm    n / Esc / Enter Cancel"
#define CONFIRM_FOOT_SHORT "y yes   n/Esc/Enter no"

/* The title of a question: the action that asks, as a name. */
static void dialog_title(char *t, size_t size)
{
	char *p;

	if (ui.cur_act == ACT_NONE || !*actions[ui.cur_act].name) {
		snprintf(t, size, "Confirm");
		return;
	}
	snprintf(t, size, "%s", actions[ui.cur_act].name);
	for (p = t; *p; p++)
		if (*p == '-')
			*p = ' ';
	if (*t >= 'a' && *t <= 'z')
		*t = (char)(*t - 'a' + 'A');
}

/* A movement key scrolls d. */
static void dialog_scroll(struct dialog *d, int c)
{
	size_t half = d->page > 1 ? d->page / 2 : 1;
	enum action act = key_action(&ui.keys, c);

	if (act == ACT_DOWN || c == KEY_DOWN || c == 'j')
		d->top++;
	else if ((act == ACT_UP || c == KEY_UP || c == 'k') && d->top)
		d->top--;
	else if (act == ACT_PAGE_DOWN || c == KEY_NPAGE)
		d->top += d->page;
	else if (act == ACT_PAGE_UP || c == KEY_PPAGE)
		d->top = d->top > d->page ? d->top - d->page : 0;
	else if (act == ACT_HALF_DOWN)
		d->top += half;
	else if (act == ACT_HALF_UP)
		d->top = d->top > half ? d->top - half : 0;
	/* the draw keeps top within the lines */
}

/*
 * d until a key answers it: the key of answers, else 0 for Esc, Enter or
 * with no_keys n and N. Too small a screen gives it up with a message.
 */
static int dialog_run(struct dialog *d, const char *answers, bool no_keys)
{
	int c;

	msg_clear();
	for (;;) {
		draw_under();
		if (!draw_dialog(d)) {
			ui.dialog_small = true;
			return 0;
		}
		refresh();
		c = user_key();
		if (c > 0 && c < 256 && strchr(answers, c))
			break;
		if (c == 27 || c == '\n' || c == '\r' || c == KEY_ENTER ||
		    (no_keys && (c == 'n' || c == 'N'))) {
			c = 0;
			break;
		}
		dialog_scroll(d, c);
	}
	/* the screen without it before the operation goes on */
	draw_under();
	return c;
}

/* The dialog of a confirmation of question over rows. */
static bool confirm_rows(const char *question, char *const *rows, size_t n,
			 line_paint_fn paint)
{
	char title[64];
	struct dialog d = { .title = title,
			    .head = question,
			    .foot = CONFIRM_FOOT,
			    .foot_short = CONFIRM_FOOT_SHORT,
			    .rows = rows,
			    .nrows = n,
			    .paint = paint };

	/* the dialog has a blank line of its own above the rows */
	while (d.nrows && !*d.rows[0]) {
		d.rows++;
		d.nrows--;
	}
	dialog_title(title, sizeof(title));
	return dialog_run(&d, "yY", true) != 0;
}

bool confirm(const char *question)
{
	return confirm_rows(question, NULL, 0, NULL);
}

bool ask_yes(struct strbuf *q)
{
	size_t n = strlen(ASK_UNDOES);
	bool yes;

	/* the key in its end only (ask.h), never in a path or a subject */
	if (q->len >= n && !strcmp(q->buf + q->len - n, ASK_UNDOES)) {
		q->len -= n;
		q->buf[q->len] = '\0';
		keys_subst(&ui.keys, ASK_UNDOES, q, false);
	}
	yes = guard_yes(confirm(q->buf));
	sb_release(q);
	return yes;
}

bool confirm_list(const char *question, char *const *rows, size_t n,
		  line_paint_fn paint)
{
	return guard_yes(confirm_rows(question, rows, n, paint));
}

int ask_choice(const char *question, const char *answers, const char *foot,
	       const char *foot_short)
{
	char title[64];
	struct dialog d = { .title = title,
			    .head = question,
			    .foot = foot,
			    .foot_short = foot_short };

	dialog_title(title, sizeof(title));
	return dialog_run(&d, answers, false);
}
