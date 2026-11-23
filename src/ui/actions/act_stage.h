/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ACTIONS_ACT_STAGE_H
#define CARVE_ACTIONS_ACT_STAGE_H

#include "ui/ui_int.h"

/* Keys that stage and unstage. */

void row_range(const struct dpane *dp, size_t *a, size_t *b);
/*
 * Mark the lines covered by rows [a, b], or exactly those marked with m if
 * there are any. A hunk header covers its hunk. Returns the number of
 * change lines marked.
 */
size_t mark_rows(struct dpane *dp, size_t a, size_t b);
/* The status entry of the selected path (either section), or NULL. */
struct file_status *cur_fs(void);
/*
 * Before a line operation in the Unstaged pane a new file becomes
 * intent-to-add and a work-tree rename gets its move staged. The lines are
 * then ordinary changes of the path in the index.
 */
int prepare_unstaged(void);
/* The selected path is a rename in the staged / unstaged section. */
bool is_rename_entry(bool staged);
void act_file_toggle(bool staged_section);
void act_space(void);
void act_mark(void);
void act_select_hunk(void);
void act_mark_pair(void);

#endif
