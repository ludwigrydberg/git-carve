/* SPDX-License-Identifier: MIT */
#ifndef CARVE_LINESONCE_H
#define CARVE_LINESONCE_H

#include "base/git.h"

/*
 * git apply --cached of patch ([--reverse]) to the index that env names,
 * whose tree is that of rev. Where a later commit changed the lines around
 * the change, the lines alone (-C0), but only where each hunk's lines,
 * from its first change to its last, occur exactly once in their file.
 * Returns 0 when applied, else -1.
 */
int apply_lines(struct repo *r, const char *const *env, const char *rev,
		const struct strbuf *patch, bool reverse);

#endif
