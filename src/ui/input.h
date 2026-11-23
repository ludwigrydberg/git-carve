/* SPDX-License-Identifier: MIT */
#ifndef CARVE_INPUT_H
#define CARVE_INPUT_H

#include "ui/ui_int.h"

/* Reading keys. */

/* "idle" or "busy" to GIT_CARVE_IDLE, when that changes */
void note_idle(bool idle);
/*
 * Before getch() blocks with nothing pending: idle, unless a key is already
 * waiting (keys sent in one write are one step). Then getch() waits again
 * as wait says.
 */
void note_wait(int wait);
/*
 * getch() for a key the user is asked for, with GIT_CARVE_IDLE told while
 * it waits
 */
int user_key(void);

#endif
