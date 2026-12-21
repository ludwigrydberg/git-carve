// SPDX-License-Identifier: MIT
/* The message box, a refusal or a warning in the middle of the screen. */
#include "ui/draw/msgbox.h"
#include "ui/ui_int.h"
#include "ui/base/text.h"
#include "ui/draw/frame.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static void wrap_push(struct wrapped *w, const char *s, size_t len)
{
	ALLOC_GROW(w->v, w->n + 1, w->alloc);
	w->v[w->n++] = xstrndup(s, len);
}

/*
 * One paragraph without newlines in lines of cols columns, broken at
 * spaces, else where it has to be, as in a long path.
 */
static void wrap_para(struct wrapped *w, const char *s, size_t len, int cols)
{
	if (!len)
		wrap_push(w, "", 0);
	while (len) {
		size_t i, brk = 0, hard = 0;

		if (text_col(s, len, len) <= cols) {
			wrap_push(w, s, len);
			return;
		}
		for (i = 1; i <= len && text_col(s, len, i) <= cols; i++) {
			if ((s[i] & 0xc0) != 0x80)
				hard = i;
			if (i < len && s[i] == ' ')
				brk = i;
		}
		if (!brk)
			brk = hard ? hard : 1;
		wrap_push(w, s, brk);
		s += brk;
		len -= brk;
		while (len && *s == ' ') {
			s++;
			len--;
		}
	}
}

/*
 * The message in lines of cols columns. A one-line message "what; what to
 * do" puts what to do apart, below.
 */
static void wrap_msg(struct wrapped *w, const char *msg, int cols)
{
	const char *semi = strstr(msg, "; ");

	if (semi && !strchr(msg, '\n')) {
		wrap_para(w, msg, (size_t)(semi - msg), cols);
		wrap_push(w, "", 0);
		wrap_para(w, semi + 2, strlen(semi + 2), cols);
		return;
	}
	wrap_text(w, msg, cols);
}

void wrap_text(struct wrapped *w, const char *s, int cols)
{
	while (*s) {
		size_t len = strcspn(s, "\n");

		wrap_para(w, s, len, cols);
		s += len;
		if (*s)
			s++;
	}
}

void wrapped_free(struct wrapped *w)
{
	size_t i;

	for (i = 0; i < w->n; i++)
		free(w->v[i]);
	free(w->v);
}

/* The box as the last draw showed it, its lines and how many fit. */
static size_t box_n, box_rows;

void draw_msg_box(void)
{
	struct wrapped wr = { 0 };
	int w, h, y0, x0, rows, i;
	char foot[96];

	w = COLS - 8 > 84 ? 84 : COLS - 8;
	if (w < 24)
		w = COLS - 2;
	/* frame, title, blank, the lines, blank, footer, frame */
	rows = LINES - 4 - 6;
	if (w < 16 || rows < 1) {
		attron(role_attr(C_ERR) | A_BOLD);
		puts_at(LINES - 1, 0, COLS, ui.msg.text);
		attroff(role_attr(C_ERR) | A_BOLD);
		return;
	}
	wrap_msg(&wr, ui.msg.text, w - 4);
	if (wr.n < (size_t)rows)
		rows = (int)wr.n;
	box_n = wr.n;
	box_rows = (size_t)rows;
	if (ui.msg.top + box_rows > box_n)
		ui.msg.top = box_n - box_rows;
	h = rows + 6;
	y0 = (LINES - h) / 2;
	x0 = (COLS - w) / 2;
	for (i = 0; i < h; i++)
		fill_line(y0 + i, x0, w);
	attron(role_attr(C_ERR) | A_BOLD);
	puts_at(y0 + 1, x0 + 2, w - 4, ui.msg.title);
	attroff(role_attr(C_ERR) | A_BOLD);
	for (i = 0; i < rows; i++)
		puts_at(y0 + 3 + i, x0 + 2, w - 4,
			wr.v[ui.msg.top + (size_t)i]);
	if (box_n > box_rows)
		snprintf(foot, sizeof(foot),
			 "up/down: scroll (lines %zu-%zu "
			 "of %zu)  any other key: close",
			 ui.msg.top + 1, ui.msg.top + box_rows, box_n);
	else
		snprintf(foot, sizeof(foot), "any key: close");
	attron(A_BOLD);
	puts_at(y0 + h - 2, x0 + 2, w - 4, foot);
	draw_frame(y0, x0, h, w);
	attroff(A_BOLD);
	wrapped_free(&wr);
}

/*
 * A key while the box is shown. True when it scrolled a long box, false
 * when it closes it.
 */
bool msg_box_key(int c)
{
	size_t last = box_n > box_rows ? box_n - box_rows : 0;
	enum action act = key_action(&ui.keys, c);

	if (!last)
		return false;
	if (act == ACT_DOWN || c == KEY_DOWN)
		ui.msg.top = ui.msg.top < last ? ui.msg.top + 1 : last;
	else if (act == ACT_UP || c == KEY_UP)
		ui.msg.top = ui.msg.top ? ui.msg.top - 1 : 0;
	else if (act == ACT_PAGE_DOWN || c == KEY_NPAGE)
		ui.msg.top = ui.msg.top + box_rows < last ?
				     ui.msg.top + box_rows :
				     last;
	else if (act == ACT_PAGE_UP || c == KEY_PPAGE)
		ui.msg.top = ui.msg.top > box_rows ? ui.msg.top - box_rows : 0;
	else
		return false;
	return true;
}
