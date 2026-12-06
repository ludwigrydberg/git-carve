/* SPDX-License-Identifier: MIT */
#ifndef CARVE_REWRITE_H
#define CARVE_REWRITE_H

#include "base/git.h"

/*
 * What a rewrite of the series without a rebase needs: what a commit
 * object says, and whether the rewrite does what the rebase would.
 */

/* What a commit object says, for writing it again. */
struct cmeta {
	struct strbuf raw;
	char *tree, *parent;
	char *aname, *amail, *adate;
	const char *msg;
	bool plain; /* one parent at most, no encoding: commit-tree makes it */
};

/*
 * Read commit oid into c (cmeta_release frees it). plain says whether
 * commit-tree can write it again as it is.
 */
int cmeta_read(struct repo *r, const char *oid, struct cmeta *c);
void cmeta_release(struct cmeta *c);

/*
 * Whether a message made here is what git commit would make: git commit
 * does more with hooks of yours, commit.cleanup, an encoding or a comment
 * character of its choice, and the rebase does it then.
 */
bool commit_as_git(struct repo *r);

/*
 * The branch HEAD is on when a change of the series can go without a
 * rebase, else NULL.
 */
char *fast_branch(struct repo *r);

#endif
