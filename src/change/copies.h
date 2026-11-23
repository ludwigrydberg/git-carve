/* SPDX-License-Identifier: MIT */
#ifndef CARVE_COPIES_H
#define CARVE_COPIES_H

#include "base/git.h"
#include "read/diff.h"

/* Finding where a new file was copied from. */

/*
 * The file in HEAD a new file is an exact copy of, else NULL. The new file
 * is read from the index when cached is set, else from the work tree, and
 * its blob comes from the diff fd if given. A copy is still a new file and
 * this only gives the note.
 */
char *copy_source(struct repo *r, const char *path, bool cached,
		  const struct fdiff *fd);

#endif
