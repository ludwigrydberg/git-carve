/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CONFLICTVIEW_H
#define CARVE_CONFLICTVIEW_H

#include "ui/ui_int.h"

/* The view of a conflicted file. */

const char *ctext_add(struct dpane *dp, char *s);
/*
 * The Unstaged pane of an unmerged file shows its conflict regions from
 * the work tree, which O and T resolve one at a time.
 */
void conflict_rows(struct dpane *dp, const char *path);
/* The rows of an unmerged file, each conflict with its sides. */
size_t conflict_view(const char *path, struct crow **out);
/*
 * The number conflict i of the nc left in path had when the file was
 * first shown, and in *total how many there were then.
 */
size_t conflict_number(const char *path, size_t nc, size_t i, size_t *total);
/* Conflict i of path was taken ours or theirs. Its number stays used. */
void conflict_resolved(const char *path, size_t nc, size_t i);
void cnums_free(void);
void crows_free(struct crow *v, size_t n);

#endif
