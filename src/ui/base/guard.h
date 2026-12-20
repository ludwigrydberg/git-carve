/* SPDX-License-Identifier: MIT */
#ifndef CARVE_GUARD_H
#define CARVE_GUARD_H

#include <stdbool.h>

/*
 * The repository a question asks about, as the screen showed it when the
 * key of the action was pressed: HEAD, its branch and the index. A git
 * from elsewhere can change any of them while the question is open, and
 * a yes then answers a question about something else.
 */

/*
 * As a key is pressed: HEAD as the screen shows it, and its branch and
 * the index as their files say (no git).
 */
void guard_arm(void);
/*
 * The answer to a question that asks to go ahead. No, or Esc, marks the
 * action declined (no undo entry, whatever changed meanwhile). The first
 * yes of the action holds only while git still says what the screen
 * showed, else it is false with the reason and the action declined too
 * (ui.guard.refused). A later yes follows the action's own steps.
 */
bool guard_yes(bool yes);
/* Forgets what guard_arm read, as the TUI ends. */
void guard_free(void);

#endif
