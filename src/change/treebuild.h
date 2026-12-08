/* SPDX-License-Identifier: MIT */
#ifndef CARVE_TREEBUILD_H
#define CARVE_TREEBUILD_H

#include "base/git.h"
#include "change/snapshot.h"

#include <sys/types.h>

/*
 * New trees from a tree and changes of some of its paths, the folders
 * along those paths made again by one git mktree --batch and the rest of
 * the tree shared. The trees are read from the cat-file running alongside.
 */
#define TREE_NOT_SIMPLE_MSG "the change is not one for a tree alone (%s)"

/* Says the change at path is not one for trees alone, and returns 1. */
int tree_not_simple(struct repo *r, const char *path);

/* A path as it is to be: oid NULL when it is gone. */
struct tree_change {
	const char *path;
	char mode[8];
	char *oid;
};

/* The git mktree --batch of a run of tree_build. */
struct tree_builder {
	pid_t pid;
	int in, out;
};

#define TREE_BUILDER_INIT { 0, -1, -1 }

int tree_builder_start(struct repo *r, struct tree_builder *b);
void tree_builder_end(struct tree_builder *b);
/*
 * The tree of in (len bytes), entries "<mode> <type> <oid>\t<name>" each
 * ending in NUL, into oid.
 */
int tree_builder_one(struct repo *r, struct tree_builder *mk, const char *in,
		     size_t len, struct strbuf *oid);
/*
 * Tree tree (NULL for none) with the changes c (sorted here) into out.
 * Returns 0, 1 when a change puts a file where a folder is or the other
 * way round (r->err says where), -1 on errors.
 */
int tree_build(struct repo *r, struct tree_builder *b, const char *tree,
	       struct tree_change *c, size_t n, struct strbuf *out);
/*
 * The tree of the index copy after, made from tree, the tree of the copy
 * before, and the entries that differ, by one git mktree: write-tree
 * would write the whole index for it (30 ms on a kernel tree). NULL when
 * that cannot be done (a conflict, a split or sparse index, a file where
 * a folder was). intent-to-add entries are in no tree.
 */
char *index_tree_from(struct repo *r, const char *tree,
		      const struct index_copy *before,
		      const struct index_copy *after);
/*
 * The mode and id of path in tree, of any kind, or *found false when there
 * is none. mode has room for 8 bytes.
 */
int tree_entry_of(struct repo *r, const char *tree, const char *path,
		  char *mode, struct strbuf *oid, bool *found);

#endif
