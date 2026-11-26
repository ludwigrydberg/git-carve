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
 * Throw the unstaged lines sel of path away, or with sel NULL all its
 * unstaged changes. A split's target tree loses them too (split_take).
 * expect as for stage_lines.
 */
int worktree_discard(struct repo *r, const char *path, const char *sel,
		     const char *expect);

/*
 * worktree_discard of every selection of v (a whole file for an empty
 * sel), all of them or none: every diff id is checked and every file
 * saved before a line goes, and when one cannot be thrown away the files
 * before it are put back.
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
