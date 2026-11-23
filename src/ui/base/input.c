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
