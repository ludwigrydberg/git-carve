/* SPDX-License-Identifier: MIT */
#ifndef CARVE_FOCUS_H
#define CARVE_FOCUS_H

#include "ui/ui_int.h"

/* The active pane and the order of the panes. */

struct dpane *active_dp(void);
/* The pane dir steps away from pane, Tab's for 1 and Shift-Tab's for -1. */
int pane_after(int pane, int dir);
/* Whether pane is on the screen, one that Tab goes to. */
bool pane_shown(int pane);
/*
 * In layout one, the diff shown, 0 for unstaged (or a commit's) and 1 for
 * staged.
 */
int one_side(void);

#endif
