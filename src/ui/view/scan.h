/* SPDX-License-Identifier: MIT */
#ifndef CARVE_SCAN_H
#define CARVE_SCAN_H

#include "ui/ui_int.h"

/* The untracked scan. */

/* Whether the last untracked scan found untracked files. */
bool scan_untracked(void);
/* ui.fs = tracked entries + untracked entries of the last scan */
void merge_status(void);
/*
 * Paths with tracked changes before that have none now, are not in the
 * index and are in the work tree became untracked (a new file unstaged):
 * list them as the scan would, not only once it runs again. Only a file
 * new in the index before (A) can; the index is asked about those in one
 * git ls-files (paths_in_index).
 */
void newly_untracked(const struct file_status *before, size_t n);
/* Start (or restart) the background scan for untracked files. */
void start_scan(void);
void scan_done(void);

#endif
