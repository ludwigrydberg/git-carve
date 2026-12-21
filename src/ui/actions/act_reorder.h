/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ACT_REORDER_H
#define CARVE_ACT_REORDER_H

#include "ui/ui_int.h"

/* drop-commit: the commit at the Series pane's cursor out of the series. */
void act_drop_commit(void);
/*
 * move-commit: the commit at the cursor moved through the series shown
 * with the movement keys, to where Enter leaves it.
 */
void act_move_commit(void);

#endif
