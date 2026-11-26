/* SPDX-License-Identifier: MIT */
#ifndef CARVE_FIXUP_H
#define CARVE_FIXUP_H

#include "base/git.h"
#include "change/batch.h"

/* fixup-to, moving a staged change into an older commit of the series. */
struct fixup_opts {
	bool amend;	     /* an amend! with a new message */
	const char *message; /* the new message of amend!, NULL for the editor */
	const char *file;    /* or that message read from a file */
	bool quiet;	     /* git commit -q */
	/*
	 * the caller staged the change on a clean index, and it is
	 * unstaged again when no commit is made
	 */
	bool was_clean;
};

/*
 * A fixup commit of commit, one of the series, for a later squash. What is
 * staged is committed as "fixup! <subject>", or with amend as "amend!
 * <subject>" with the new message, where staged changes are optional.
 */
int fixup_commit(struct repo *r, const char *commit,
		 const struct fixup_opts *o);

/*
 * fixup-to commits what is staged as "fixup! <subject>" and autosquashes
 * it into commit. was_clean says the caller staged exactly the selection
 * on a clean index, and a failure or abort then unstages it again.
 * Otherwise it stays staged. Returns 0 when done, or 1 when the rebase
 * stopped at a conflict, with a message in r->err.
 */
int fixup_to(struct repo *r, const char *commit, bool was_clean);
/*
 * fixup-to of what is staged, with expect (if not NULL) the id of every
 * staged change (fdiffs_id) that was shown: nothing moves when what is
 * staged changed since.
 */
int fixup_to_staged(struct repo *r, const char *commit, const char *expect);
/*
 * fixup-to of the unstaged lines of v (a whole file for an empty sel),
 * all of them staged first (stage_batch) on an index that must have
 * nothing staged and then moved in one rewrite. When the lines of a file
 * cannot be staged the index is as it was and nothing moves.
 */
int fixup_to_lines(struct repo *r, const char *commit, const struct line_sel *v,
		   size_t n);

/*
 * The tree of commit with the staged change (as fixup-to builds it to put
 * right after commit), or NULL when the change does not apply there.
 */
char *change_tree_onto(struct repo *r, const char *commit);

/*
 * fixup-to into n commits in one rebase. trees[i] is targets[i] with its
 * part of the change (change_tree_onto), targets[0] is the oldest, and the
 * index holds the whole change. Returns as fixup_to does.
 */
int fixup_trees(struct repo *r, char *const *targets, char *const *trees,
		size_t n, bool was_clean);
/*
 * After the rebase of a fixup-to or a squash got through, check the series
 * against the tree it must end in and put the work tree back.
 */
int fixup_finish(struct repo *r);

#endif
