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
/* Whether the git checked is major.minor or newer. */
bool git_at_least(const struct repo *r, int major, int minor);
#endif
