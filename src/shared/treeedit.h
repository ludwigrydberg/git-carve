/* SPDX-License-Identifier: MIT */
#ifndef CARVE_TREEEDIT_H
#define CARVE_TREEEDIT_H

#include "base/git.h"

/*
 * Patches applied to trees, without the index or the work tree. Each job
 * is a tree, a patch of git diff (no renames, copies, mode changes,
 * binaries or links) and the paths it changes. The files of those paths
 * go into a temporary folder outside the repository, git apply changes
 * them there, one git hash-object stores them, and one git mktree --batch
 * makes the new trees along their paths. The rest of each tree is shared.
 */
struct tree_job {
	const char *tree; /* the tree id */
	const char *patch;
	size_t len;
	bool reverse; /* applied reversed */
	const char *const *paths;
	size_t npaths;
	char *out; /* the new tree id, set by trees_apply, to free */
};

/*
 * Every job applied, each one's tree in its out. Returns 0, 1 when a patch
 * does not apply or is not of the kind above (r->err says which), -1 on
 * errors. Nothing changes but new objects.
 */
int trees_apply(struct repo *r, struct tree_job *jobs, size_t n);

#endif
