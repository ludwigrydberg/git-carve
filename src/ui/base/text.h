/* SPDX-License-Identifier: MIT */
#ifndef CARVE_TEXT_H
#define CARVE_TEXT_H

#include "ui/ui_int.h"

/* Putting text on the screen. */

/*
 * The attribute for a role. That is its colour pair, or without colours an
 * attribute that keeps the role visible, and markers carry the rest.
 */
attr_t role_attr(int role);
/*
 * Draw s at (y, x) in at most maxw columns, leaving out its first skip
 * display columns for horizontal scrolling. Tabs expand from the start of
 * s, and control characters show as ^X. Returns the columns drawn.
 */
int put_text_from(int y, int x, int maxw, const char *s, size_t len, int skip);
int put_text(int y, int x, int maxw, const char *s, size_t len);
/*
 * A diff line's text as put_text_from draws it, its tab stops counted
 * from dt->col (the + or - of a line in git show's text makes it -1),
 * and with gl a tab as an arrow and the spaces from dt->trail on
 * (text_trailing of the whole line, minus where s starts) as dots.
 */
struct diff_text {
	int skip;     /* display columns left out, for scrolling */
	int col;      /* the tab grid's column where s starts */
	size_t trail; /* the trailing spaces, from this byte of s on */
};
int put_diff_text(int y, int x, int maxw, const char *s, size_t len,
		  const struct diff_text *dt);
/* The text of a diff pane's line d, as put_diff_text draws it. */
int put_dline(int y, int x, int maxw, const struct dline *d, int skip);
/* Where the trailing spaces and tabs of s (len bytes) start. */
size_t text_trailing(const char *s, size_t len);
int puts_at(int y, int x, int maxw, const char *s);
/* Display column where byte n of s starts, measured as put_text_from does. */
int text_col(const char *s, size_t len, size_t n);
/*
 * Whitespace errors on an added line, as git diff shows them per
 * core.whitespace. That is trailing whitespace (blank-at-eol, a CR
 * included) and spaces before a tab in the indent (space-before-tab).
 */
void draw_ws_errors(int y, int x, int maxw, const struct dline *d, int skip);
/*
 * Where text is cut off, a mark says on which side it goes on, and with
 * that which of h and l brings it into view.
 */
const char *more_left(void);
const char *more_right(void);
int max_int(int a, int b);
/* Mark the last column of a row whose text goes on past it. */
void mark_more_right(int y, int x, int w, int text_w);
/*
 * Draw the columns of s from start on in at most maxw columns, with a mark
 * at either side where text is cut off. start is kept within what the row
 * needs, at most the end of s in view, and a row that fits never moves.
 * Returns how far this row can scroll, the start that shows its end.
 */
int puts_window(int y, int x, int maxw, const char *s, int start);
/*
 * A path in at most maxw columns, cut in the middle (middle_cut), or with
 * off columns scrolled, its end in view and more of its start with each (h
 * in the Files pane). Returns how far off can go for this row.
 */
int puts_scrolled(int y, int x, int maxw, const char *s, int off);
/*
 * The changed words of a line paired with one on the other side (-a +A):
 * reverse video (bold and underlined on the cursor row or without
 * colours) over what changed.
 */
void draw_intraline(int y, int x, int maxw, const struct hunk *h, size_t j,
		    int skip, bool cursor);
/*
 * Question q in at most maxw columns, its words and its answer keys (from
 * its last " [" on) never cut. On one line if its longest subject in
 * quotes, shortened down to SUBJECT_MIN columns with an ellipsis, lets
 * it. Else over more lines, a newline between them, broken at its spaces,
 * with the subject whole when maxlines hold it and shortened when not.
 * Returns the number of lines, 0 when it needs more than maxlines.
 */
#define SUBJECT_MIN 12
int fit_question(const char *q, int maxw, int maxlines, struct strbuf *out);
/* Columns of s, counted in code points, which is enough for these lines. */
size_t text_cols(const char *s);
chtype line_ch(chtype acs, char ascii);
/* Blank w columns from (y, x). */
void fill_line(int y, int x, int w);
/* Colours, unless the terminal has none or NO_COLOR is set. */
void init_colors(void);

#endif
