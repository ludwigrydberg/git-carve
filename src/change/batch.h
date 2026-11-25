/* SPDX-License-Identifier: MIT */
#ifndef CARVE_BATCH_H
#define CARVE_BATCH_H

#include "base/git.h"
#include "change/patch.h"

/* Lines of a file: sel of path's diff, which has the id expect. */
struct line_sel {
	const char *path, *sel, *expect;
};

/*
 * stage_lines (or with PATCH_UNSTAGE unstage) of the selections of v, all
 * of them or none: the steps run on a copy of the index (GIT_INDEX_FILE),
 * which becomes the index when all went through and no other git wrote it
 * meanwhile. On failure the index is as it was, with what another git
 * wrote, and r->untouched says so. An empty sel is the whole file, binary
 * or a mode change too (stage_files, unstage_files).
 */
int stage_batch(struct repo *r, const struct line_sel *v, size_t n,
		enum patch_dir dir);

#endif
