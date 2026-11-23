/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ACTIONS_ACT_TABLE_H
#define CARVE_ACTIONS_ACT_TABLE_H

#include "ui/ui_int.h"

/* Running an action. */

/*
 * Run act, the action of key c, unless the state intercepts it. Returns
 * false when the TUI quits.
 */
bool handle_action(enum action act, int c);

#endif
