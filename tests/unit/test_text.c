// SPDX-License-Identifier: MIT
/*
 * Text on the screen, drawn on a screen that newterm makes on /dev/null and
 * read back: tabs, control characters, cutting at the width, scrolling, the
 * marks where text goes on, paths cut in the middle, wide characters.
 */
#include "ui/ui_int.h"
#include "ui/base/text.h"
#include "unit.h"

#include <locale.h>
#include <stdio.h>
#include <string.h>

/* Row y of the screen from column 0, its trailing blanks left out. */
static const char *row(int y)
{
	static char buf[256];
	int n;

	n = mvinnstr(y, 0, buf, COLS < 255 ? COLS : 255);
	if (n < 0)
		n = 0;
	buf[n] = '\0';
	while (n > 0 && buf[n - 1] == ' ')
		buf[--n] = '\0';
	return buf;
}

static void test_put_text(void)
{
	erase();
	/* a tab goes to the next stop of eight */
	CHECK_INT(put_text(0, 0, 20, "ab\tc", 4), 9);
	CHECK_STR(row(0), "ab      c");
	/* control characters as ^X, DEL as ^? */
	CHECK_INT(put_text(1, 0, 20,
			   "a\x01"
			   "b\x7f",
			   4),
		  6);
	CHECK_STR(row(1), "a^Ab^?");
	/* cut at the width, and ^X only whole */
	CHECK_INT(put_text(2, 0, 4, "abcdef", 6), 4);
	CHECK_STR(row(2), "abcd");
	CHECK_INT(put_text(3, 0, 4, "abc\x01", 4), 3);
	CHECK_STR(row(3), "abc");
	/* the first columns scrolled off, also into a tab */
	CHECK_INT(put_text_from(4, 0, 3, "abcdef", 6, 2), 3);
	CHECK_STR(row(4), "cde");
	CHECK_INT(put_text_from(5, 0, 10, "\tx", 2, 4), 5);
	CHECK_STR(row(5), "    x");
	CHECK_INT(put_text_from(6, 0, 10, "ab", 2, 5), 0);
}

static void test_text_col(void)
{
	CHECK_INT(text_col("ab\tc", 4, 3), 8);
	CHECK_INT(text_col("ab\tc", 4, 4), 9);
	CHECK_INT(text_col("a\x01", 2, 2), 3);
	CHECK_INT(text_col("abc", 3, 10), 3);
	/* code points, whatever the locale */
	CHECK_INT(text_cols("a\xc3\xa9\xe6\xbc\xa2"), 3);
}

static void test_window(void)
{
	erase();
	/* fits, and never moves */
	CHECK_INT(puts_window(0, 0, 6, "abc", 3), 0);
	CHECK_STR(row(0), "abc");
	/* ten columns in six, the end mark at the start */
	CHECK_INT(puts_window(1, 0, 6, "0123456789", 0), 5);
	CHECK_STR(row(1), "01234>");
	/* in the middle, marks at both sides */
	CHECK_INT(puts_window(2, 0, 6, "0123456789", 3), 5);
	CHECK_STR(row(2), "<3456>");
	/* past the end it stops at the end */
	CHECK_INT(puts_window(3, 0, 6, "0123456789", 99), 5);
	CHECK_STR(row(3), "<56789");
	/* the mark of text that goes on past the last column */
	mark_more_right(4, 0, 5, 7);
	CHECK_STR(row(4), "    >");
	mark_more_right(5, 0, 5, 5);
	CHECK_STR(row(5), "");
}

static void test_scrolled(void)
{
	const char *p = "drivers/net/ethernet/intel/foo.c";

	erase();
	/* cut in the middle, the top directory and the file name kept */
	CHECK_INT(puts_scrolled(0, 0, 20, p, 0), 13);
	CHECK_STR(row(0), "drivers/~intel/foo.c");
	/* scrolled, more of the start with each step */
	CHECK_INT(puts_scrolled(1, 0, 20, p, 5), 13);
	CHECK_STR(row(1), "<net/ethernet/intel>");
	CHECK_INT(puts_scrolled(2, 0, 20, p, 13), 13);
	CHECK_STR(row(2), "drivers/net/etherne>");
	/* a short path as it is */
	CHECK_INT(puts_scrolled(3, 0, 20, "a/b.c", 0), 0);
	CHECK_STR(row(3), "a/b.c");
}

/* Wide characters take two columns and are never cut in half. */
static void test_wide(void)
{
	/* 漢 and 字, two columns each */
	const char *s = "\xe6\xbc\xa2\xe5\xad\x97x";

	CHECK_INT(text_col(s, strlen(s), strlen(s)), 5);
	CHECK_INT(text_col(s, strlen(s), 3), 2);
	erase();
	/* the second does not fit in three columns */
	CHECK_INT(put_text(0, 0, 3, s, strlen(s)), 2);
	/* one cut by the left edge leaves a blank */
	CHECK_INT(put_text_from(1, 0, 10, s, strlen(s), 1), 4);
	/* a byte that is no character shows as ? */
	CHECK_INT(put_text(2, 0, 10,
			   "a\xff"
			   "b",
			   3),
		  3);
	CHECK_STR(row(2), "a?b");
}

int main(void)
{
	FILE *out = fopen("/dev/null", "w"), *in = fopen("/dev/null", "r");
	bool utf8;

	utf8 = setlocale(LC_ALL, "en_US.UTF-8") || setlocale(LC_ALL, "C.UTF-8");
	if (!out || !in || !newterm("xterm", out, in)) {
		printf("text: SKIP, no terminal for newterm\n");
		return 0;
	}
	resize_term(24, 80);
	ui.cfg.tabw = 8;
	RUN(test_put_text);
	RUN(test_text_col);
	RUN(test_window);
	RUN(test_scrolled);
	if (utf8) {
		ui.cfg.utf8 = true;
		RUN(test_wide);
	} else {
		printf("text: wide characters skipped, no UTF-8 locale\n");
	}
	endwin();
	return unit_done("text");
}
