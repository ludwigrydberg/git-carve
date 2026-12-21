// SPDX-License-Identifier: MIT
/*
 * Reading a key, and telling GIT_CARVE_IDLE when the TUI waits for one, for
 * the tests that count what keys cause.
 */
#include "ui/base/input.h"
#include "ui/ui_int.h"

#include <stdio.h>

void note_idle(bool idle)
{
	FILE *f;

	if (!ui.idle_file || ui.idle == idle)
		return;
	ui.idle = idle;
	f = fopen(ui.idle_file, "a");
	if (f) {
		fputs(idle ? "idle\n" : "busy\n", f);
		fclose(f);
	}
}

void note_wait(int wait)
{
	int c;

	if (!ui.idle_file)
		return;
	timeout(0);
	c = getch();
	timeout(wait);
	if (c != ERR)
		ungetch(c);
	else
		note_idle(true);
}

int user_key(void)
{
	int c;

	note_wait(-1);
	c = getch();
	note_idle(false);
	return c;
}

int key_waiting(void)
{
	int c;

	timeout(0);
	c = getch();
	/* outside the wait for a key, getch() blocks */
	timeout(-1);
	return c;
}

bool is_move_key(int c)
{
	switch (key_action(&ui.keys, c)) {
	case ACT_DOWN:
	case ACT_UP:
	case ACT_PAGE_DOWN:
	case ACT_PAGE_UP:
	case ACT_TOP:
	case ACT_BOTTOM:
	case ACT_HALF_DOWN:
	case ACT_HALF_UP:
		return true;
	default:
		return c == KEY_DOWN || c == KEY_UP;
	}
}

bool key_stops_load(void)
{
	enum action a;
	int c;

	timeout(0);
	c = getch();
	/* outside the wait for a key, getch() blocks */
	timeout(-1);
	if (c == ERR)
		return false;
	ungetch(c);
	a = key_action(&ui.keys, c);
	return c == 27 || a == ACT_QUIT || a == ACT_NEXT_FILE ||
	       a == ACT_PREV_FILE || a == ACT_NEXT_COMMIT ||
	       a == ACT_PREV_COMMIT ||
	       ((ui.active == P_FILES || ui.active == P_SERIES) &&
		is_move_key(c));
}
