/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ACTIONS_ACT_OPEN_H
#define CARVE_ACTIONS_ACT_OPEN_H

/*
 * E: the whole work-tree file in $EDITOR. From a diff at the cursor's
 * line, a commit's line followed to the work tree (the nearest when it
 * changed since, the new name of a rename). From the Series pane one of
 * the commit's files (or the changed files on the work tree row), chosen
 * from a list, at the first line the commit changed.
 */
void act_open_whole(void);

#endif
