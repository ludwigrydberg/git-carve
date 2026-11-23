// SPDX-License-Identifier: MIT
/*
 * The layout of the panes for every terminal size from the smallest the
 * TUI draws on, on a screen that newterm makes on /dev/null. The frames
 * stay on the screen and apart, the diff of each pane inside its frame,
 * side by side or stacked as carve.narrowWidth says.
 */
#include "ui/ui_int.h"
#include "ui/draw/layout.h"
#include "unit.h"

#include <stdio.h>

static bool shown(int pane)
{
	return ui.lay.box[pane].h > 0;
}

/* Whether the frames of two panes share a cell. */
static bool overlap(int a, int b)
{
	const struct box *p = &ui.lay.box[a], *q = &ui.lay.box[b];

	return p->y < q->y + q->h && q->y < p->y + p->h && p->x < q->x + q->w &&
	       q->x < p->x + p->w;
}

/* What every layout keeps, at the size the screen has now. */
static void check_layout(const char *what)
{
	int before = unit_failures;
	int k, j;

	for (k = 0; k < NPANES; k++) {
		const struct box *b = &ui.lay.box[k];

		if (!shown(k))
			continue;
		/* under the title row and above the status and message rows */
		CHECK(b->y >= 1 && b->y + b->h <= LINES - 2);
		CHECK(b->x >= 0 && b->w > 0 && b->x + b->w <= COLS);
		for (j = k + 1; j < NPANES; j++)
			CHECK(!shown(j) || !overlap(k, j));
	}
	CHECK(shown(P_FILES));
	CHECK(shown(P_UNSTAGED) || shown(P_STAGED));
	for (k = 0; k < 2; k++) {
		const struct box *b = &ui.lay.box[P_UNSTAGED + k];
		const struct dpane *dp = &ui.dp[k];

		if (!shown(P_UNSTAGED + k))
			continue;
		/* the diff inside its frame */
		CHECK(dp->h > 0);
		CHECK(dp->y > b->y && dp->y + dp->h <= b->y + b->h - 1);
		CHECK(dp->x == b->x + 1 && dp->w == b->w - 2);
	}
	CHECK(ui.lay.stacked == (COLS < ui.lay.narrow_width));
	if (unit_failures != before)
		fprintf(stderr, "  at %dx%d, %s\n", COLS, LINES, what);
}

static void test_sizes(void)
{
	int c, l, one;

	for (one = 0; one < 2; one++) {
		ui.lay.one = one;
		for (c = MIN_COLS; c <= 230 && !unit_failures; c += 7)
			for (l = MIN_LINES; l <= 70 && !unit_failures; l += 3) {
				resize_term(l, c);
				layout();
				check_layout(one ? "one" : "two");
			}
	}
	ui.lay.one = true;
}

/* Zoomed, the active diff pane has the whole screen to itself. */
static void test_zoom(void)
{
	resize_term(40, 120);
	ui.active = P_UNSTAGED;
	ui.lay.zoom = true;
	layout();
	CHECK(shown(P_UNSTAGED));
	CHECK(!shown(P_FILES) && !shown(P_STAGED) && !shown(P_SERIES));
	CHECK_INT(ui.lay.box[P_UNSTAGED].x, 0);
	CHECK_INT(ui.lay.box[P_UNSTAGED].w, COLS);
	ui.lay.zoom = false;
	ui.active = P_FILES;
}

/* Sizes asked for with Ctrl-W stay within what the screen allows. */
static void test_resize(void)
{
	resize_term(40, 120);
	ui.lay.want_left_w = 1000;
	layout();
	check_layout("left side as wide as it can be");
	CHECK(ui.lay.box[P_UNSTAGED].w >= 19);
	ui.lay.want_left_w = 1;
	layout();
	check_layout("left side as narrow as it can be");
	CHECK(ui.lay.box[P_FILES].w >= 13);
	ui.lay.want_left_w = 0;
	resize_term(40, 80);
	ui.lay.want_list_h = 1000;
	layout();
	check_layout("stacked lists as high as they can be");
	ui.lay.want_list_h = 0;
}

int main(void)
{
	FILE *out = fopen("/dev/null", "w"), *in = fopen("/dev/null", "r");

	if (!out || !in || !newterm("xterm", out, in)) {
		printf("layout: SKIP, no terminal for newterm\n");
		return 0;
	}
	ui.lay.narrow_width = 100;
	ui.lay.one = true;
	ui.active = P_FILES;
	RUN(test_sizes);
	RUN(test_zoom);
	RUN(test_resize);
	endwin();
	return unit_done("layout");
}
