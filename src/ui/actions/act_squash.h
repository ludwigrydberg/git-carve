/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ACTIONS_ACT_SQUASH_H
#define CARVE_ACTIONS_ACT_SQUASH_H

/* Squash into, from the Series pane. */

/* m in the Series pane: mark or unmark the commit under the cursor. */
void act_series_mark(void);
/*
 * gs: the marked commits (none: the cursor's) into an older commit picked
 * from a list, with its message or all of them edited together.
 */
void act_squash_into(void);
/* gt: your Signed-off-by on the commit under the cursor or the marked. */
void act_signoff_series(void);

#endif
