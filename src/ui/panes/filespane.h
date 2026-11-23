/* SPDX-License-Identifier: MIT */
#ifndef CARVE_PANES_FILESPANE_H
#define CARVE_PANES_FILESPANE_H

#include "ui/ui_int.h"

/* Drawing the Files pane. */

/* Whether the Files pane lists work-tree changes (not just a commit). */
bool worktree_items(void);
void draw_files(void);

#endif
