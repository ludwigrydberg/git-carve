/* SPDX-License-Identifier: MIT */
#ifndef CARVE_PREFIX_H
#define CARVE_PREFIX_H

#include "ui/ui_int.h"

/*
 * The second key after the prefix key first (g). A key already waiting
 * comes at once. Else a hint on the message line says what can follow
 * while it waits, with no time limit.
 */
int prefix_key(int first);
/*
 * After first and ?: the keys that follow first in the pane in focus in a
 * list, to choose one by Enter or by its second key. Returns its action,
 * or ACT_NONE when cancelled or there is none.
 */
enum action prefix_menu(int first);

#endif
