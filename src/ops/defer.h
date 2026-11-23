/* SPDX-License-Identifier: MIT */
#ifndef CARVE_DEFER_H
#define CARVE_DEFER_H

#include "base/git.h"

/* defer, moving lines out of an older commit into a new one after it. */
/*
 * defer moves the lines spec selects in commit's diff of path out of it,
 * into a new commit right after it, or after the commit after. msg may be
 * NULL for the editor. Returns 0 when done, or 1 when it stopped at a
 * conflict.
 */
int defer_lines(struct repo *r, const char *commit, const char *path,
		const char *spec, const char *after, const char *msg);
/* The rebase of a defer, from its start or after a conflict. */
int defer_run(struct repo *r);

#endif
