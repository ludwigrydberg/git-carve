/* SPDX-License-Identifier: MIT */
#ifndef CARVE_GITVER_H
#define CARVE_GITVER_H

#include "base/git.h"

/* The git version git carve needs, checked once per git binary. */

/* Minimum supported git version. */
#define GIT_MIN_MAJOR 2

#define GIT_MIN_MINOR 26

/*
 * check_git_version, skipped when the git in PATH is the same file (path,
 * mtime and size) as when it last passed. That is remembered in
 * ~/.cache/git-carve/git-version.
 */
int check_git_version_cached(struct repo *r);

int parse_git_version(const char *s, int *major, int *minor);

/*
 * What git carve uses of a git newer than the minimum. Code that needs
 * such a feature asks git_can, never the version, and a new feature gets
 * its row in the table of gitver.c with the version measured and why
 * (CONTRIBUTING.md). Raising the minimum removes rows.
 */
enum git_cap {
	GIT_DIFF_FILES_ITA,    /* diff-files says intent-to-add is new */
	GIT_APPLY_CACHED_3WAY, /* git apply --cached --3way */
	GIT_IDENT_DOT,	       /* a name keeps a "." at its ends */
	GIT_REPLAY,	       /* git replay */
	GIT_MERGE_TREE_STREAM, /* merge-tree --stdin answers at once */
	GIT_REPLAY_REF_ACTION, /* git replay --ref-action */
	GIT_CAPS
};

/*
 * Whether the git checked has cap. The test flag no-cap-<name> (the name
 * of its row) says no, for the rows whose fallback holds on any git.
 */
bool git_can(const struct repo *r, enum git_cap cap);
/*
 * The git in PATH and what of the table it has, a line each, for git
 * carve --version. -1 with the error when git does not run.
 */
int git_caps_describe(struct repo *r, struct strbuf *out);
#endif
