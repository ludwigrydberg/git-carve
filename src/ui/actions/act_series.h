/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ACTIONS_ACT_SERIES_H
#define CARVE_ACTIONS_ACT_SERIES_H

#include "ui/ui_int.h"

/* Keys of the Series pane. */

void sv_select(long row);
void series_goto(void);
void act_load_diff(void);
void act_commit_out(void);
void act_commit_drop(void);
void act_commit_move_to(void);
void act_reword(void);
void act_commit_edit(void);
void act_next_commit(void);
void act_prev_commit(void);
void act_show_commit(void);

#endif
