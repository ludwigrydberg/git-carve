/* SPDX-License-Identifier: MIT */
#ifndef CARVE_WORKTREE_H
#define CARVE_WORKTREE_H

#include "base/git.h"
#include "change/batch.h"

/*
 * Changes of the work tree that a split in progress must know of, for the
 * frontends that run one operation per request (the CLI, git-carve-serve).
 */

/*
 * Throw away the unstaged lines of every selection of v (all of a file's
 * unstaged changes for an empty sel), and from the target of a split in
 * progress too (split_take), all of them or none: every file is saved
 * and every diff id checked before a line goes, a file is written only
 * while it is as it was saved, and when one cannot be thrown away the
 * files before it are put back.
 */
int worktree_discard_batch(struct repo *r, const struct line_sel *v, size_t n);

/*
 * Our (or with theirs their) side of conflict n of path (0: all of
 * them), as one undo entry of the conflict.
 */
int worktree_resolve(struct repo *r, const char *path, int n, bool theirs);

/*
 * The substitution expr (s/a/b/[gi]) on the lines sel of path's unstaged
 * diff in the work tree, or with sel NULL on the whole file. expect as for
 * stage_lines. Returns the number of lines changed, none being an error,
 * or -1.
 */
int worktree_substitute(struct repo *r, const char *path, const char *sel,
			const char *expr, const char *expect);

/* git rm of path, refused while splitting. */
int worktree_remove(struct repo *r, const char *path);

#endif
