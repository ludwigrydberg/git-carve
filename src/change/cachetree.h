/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CACHETREE_H
#define CARVE_CACHETREE_H

#include "base/git.h"
#include "change/snapshot.h"

/*
 * The tree of the index copy c, as write-tree would write it, from the
 * folders its tree cache holds and one git mktree for the others: a line
 * staged makes only the folders above it invalid. write-tree would write
 * the whole index for it (40 ms on a kernel tree). NULL when that cannot
 * be done (no tree cache, a conflict, a split or sparse index).
 */
char *index_tree_cached(struct repo *r, const struct index_copy *c);
/*
 * The tree of the index file now, as write-tree would write it, with at
 * most a git mktree where write-tree would write the whole index: the root
 * of its tree cache, or the tree before (of the index copy was) with the
 * entries that differ from was, or as index_tree_cached. *stamp becomes
 * the stamp of the index read for the first two. NULL when none can make
 * it (a conflict, a split or sparse index).
 */
char *index_file_tree(struct repo *r, const char *before,
		      const struct index_copy *was, char **stamp);

#define TREE_CHECK_MSG "the tree of the index is %s, not %s"

#endif
