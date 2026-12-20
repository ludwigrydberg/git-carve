/* SPDX-License-Identifier: MIT */
#ifndef CARVE_REORDER_H
#define CARVE_REORDER_H

#include "base/git.h"
#include "ops/squash.h"

/*
 * A whole commit of the series dropped, or moved to another place in it,
 * as git rebase -i does with its todo. Made on trees where that does the
 * same (treeseq.h), else by a rebase that stops on a conflict for continue
 * or abort. A move keeps the series' tree. A drop changes the files of the
 * commit, in the index and the work tree, so your changes must not touch
 * them, and a drop that needs a rebase needs a clean work tree.
 */
struct reorder {
	struct squash_plan s; /* the series, oldest first */
	size_t at;	      /* the commit dropped or moved */
	bool drop;
	/* a move: the commit it goes on top of, or -1 for the series' base */
	long onto;
	size_t first;  /* the oldest commit rewritten */
	size_t *order; /* the commits from first as they will be */
	size_t norder;
	/*
	 * after reorder_predict: the commits of order the rewrite leaves
	 * empty and drops (gone[i] for order[i]), how many, and whether
	 * that is known
	 */
	bool *gone;
	size_t ngone;
	bool known;
};

/*
 * The plan to drop commit id (onto NULL) or move it on top of onto, a
 * commit of the series or the one below it. Returns 0, 2 for a move to
 * where it is, on top of itself or of the one below it (r->err says so),
 * and -1 when refused. Two gits and the series' one. Only a plan of 0
 * needs reorder_release.
 */
int reorder_plan(struct repo *r, const char *id, const char *onto,
		 struct reorder *p);

/*
 * Rewrite as planned. Returns 0 when done (*msg says what), 1 when it
 * stopped on a conflict (r->err says how to go on) and -1 when nothing
 * changed (r->err says why).
 */
int reorder_run(struct repo *r, struct reorder *p, struct strbuf *msg);

void reorder_release(struct reorder *p);

/*
 * Which later commits the rewrite leaves empty, for the question. Unknown
 * where only the rebase can tell (a conflict, git without merge-tree
 * --stdin). One git merge-tree.
 */
void reorder_predict(struct repo *r, struct reorder *p);

/*
 * The series from the plan's first commit as it will be, newest first,
 * a line each: "<short id> <subject>", the moved one marked with "*",
 * the dropped one and those left empty (reorder_predict) as "- <short id>
 * <subject>", and last the commit they sit on, which stays.
 */
void reorder_describe(const struct reorder *p, struct strbuf *out);

/*
 * The question before the rewrite: what it does, how many commits get new
 * ids, which are left empty and go too (after reorder_predict), and the
 * series as it will be (reorder_describe), which names them.
 */
void reorder_question(const struct reorder *p, struct strbuf *q);

/* The files commit id changes, for undo of its drop. One git. */
int commit_paths(struct repo *r, const char *id, struct argv *out);

#endif
