/* SPDX-License-Identifier: MIT */
#ifndef CARVE_DIFFSCAN_H
#define CARVE_DIFFSCAN_H

#include "base/git.h"
#include "read/diffload.h"

/* Searching the diffs of all changed files. */

/*
 * The changed paths whose unstaged (or staged) diff may have a line that
 * smart_match() finds pat in, both paths of a rename. It reads the old
 * and the new content of every changed file, from the work tree and
 * through git cat-file, and makes no diff. That is many times faster than
 * the diffs of a huge change set. A key stops it as opts' limits say, and
 * then nothing is found.
 */
int diff_paths_matching(struct repo *r, bool cached, const char *pat,
			const struct diff_opts *opts, struct argv *paths);

/* Every tracked file's unstaged (or staged) diff, from one git diff. */
int load_diff_all(struct repo *r, bool cached, const struct diff_opts *opts,
		  struct fdiff **out, size_t *n);

#endif
