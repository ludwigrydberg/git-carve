/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CONFLICTVIEW_H
#define CARVE_CONFLICTVIEW_H

#include "ui/ui_int.h"
#include "change/conflictview.h"

/* The view of a conflicted file. */

const char *ctext_add(struct dpane *dp, char *s);
/*
 * The Unstaged pane of an unmerged file shows its conflict regions from
 * the work tree, which O and T resolve one at a time.
 */
void conflict_rows(struct dpane *dp, const char *path);
#endif
