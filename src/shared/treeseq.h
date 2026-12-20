/* SPDX-License-Identifier: MIT */
#ifndef CARVE_TREESEQ_H
#define CARVE_TREESEQ_H

#include "base/git.h"

/*
 * The commits of a rebase -i made on trees instead of the work tree: one
 * git merge-tree for every merge, one git fast-import for every commit,
 * whatever their number.
 */

/* A step: a pick, or a change folded into the commit made last. */
struct tseq_step {
	const char *pick; /* a commit, or NULL for a fold */
	/*
	 * a fold: the change of commit change against its parent, or from
	 * tree base to tree to (all NULL: none)
	 */
	const char *change;
	const char *base, *to;
	/* a fold: the commit's new message, as git commit -F cleans it */
	const char *msg;
};

/*
 * The steps on top of commit onto, as git rebase -i makes them: a pick
 * whose parent is the commit so far stays as it is, a fold keeps the
 * author and the message of its commit (the new one with msg), and the
 * committer is you. The commits go into ref (TSEQ_REF), and the last of
 * them into new_tip. Returns 0, 1 where only the rebase does it the same
 * (a conflict, a commit made empty, one commit-tree cannot write again)
 * and -1 on errors.
 */
int tseq_run(struct repo *r, const char *onto, const struct tseq_step *s,
	     size_t n, struct strbuf *new_tip);

/*
 * The picks of commits on top of commit onto that a rebase would leave
 * empty and drop, on trees alone: gone[i] for picks[i]. A commit that
 * starts empty stays. Returns how many, or -1 when only the rebase can
 * tell (a conflict, git without merge-tree --stdin) and on errors (r->err
 * says which). One git merge-tree for every merge.
 */
int tseq_empties(struct repo *r, const char *onto, const char *const *picks,
		 size_t n, bool *gone);

/* Where tseq_run writes its commits, until tseq_finish. */
#define TSEQ_REF "refs/worktree/carve/seq"

/*
 * Move HEAD's branch from old to new_tip (a reflog entry with why), and
 * remove TSEQ_REF, in one transaction.
 */
int tseq_finish(struct repo *r, const char *old, const char *new_tip,
		const char *why);
/* Remove TSEQ_REF after a tseq_run that is not to be finished. */
void tseq_drop(struct repo *r);

#endif
