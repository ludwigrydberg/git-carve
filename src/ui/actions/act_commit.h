/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ACTIONS_ACT_COMMIT_H
#define CARVE_ACTIONS_ACT_COMMIT_H

#include "ui/ui_int.h"

#include "ops/absorb.h"

/* Keys that make commits and run operations. */

void act_commit(bool amend);
void act_split(void);
void act_abort(void);
void act_fixup(void);
void act_fixup_commit(bool amend);
void act_squash(void);
void act_series_abort(void);
void act_undo(void);
void act_absorb(void);
void act_finish(void);
void act_message_edit(void);

#endif
