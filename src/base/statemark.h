/* SPDX-License-Identifier: MIT */
#ifndef CARVE_STATEMARK_H
#define CARVE_STATEMARK_H

#include "base/git.h"

/*
 * A mark of HEAD, the index, the status of the tracked files and path's
 * size and time (path may be NULL), which a change of any changes, with
 * its length (it holds NULs) in *len. For the test flag check-undo.
 */
char *repo_state_mark(struct repo *r, const char *path, size_t *len);

#endif
