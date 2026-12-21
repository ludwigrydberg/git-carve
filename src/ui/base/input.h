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
/* The key already waiting, or ERR without blocking. */
int key_waiting(void);
/* Whether key c moves the cursor of a list or a diff (j, k, PgDn, G...). */
bool is_move_key(int c);
/*
 * Whether the key waiting stops a slow diff load, which it stays there for.
 * Only Esc, quitting and moving on to another file or commit do. Any other
 * key (Tab, Space...) is meant for the diff and waits for it.
 */
bool key_stops_load(void);

#endif
