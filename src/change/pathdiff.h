/* SPDX-License-Identifier: MIT */
#ifndef CARVE_PATHDIFF_H
#define CARVE_PATHDIFF_H

#include "base/git.h"
#include "read/diffload.h"

/*
 * The unstaged (or staged) diff of path as the line operations see it: a
 * rename against its old file, as it will be staged. note gets "renamed
 * from <old>" or "new file, a copy of <old>" when it is one. *out is NULL
 * when path has no changes. Every frontend shows this diff.
 */
int load_path_diff(struct repo *r, const char *path, bool cached,
		   const struct diff_opts *opts, struct fdiff **out,
		   struct strbuf *note);

#endif
