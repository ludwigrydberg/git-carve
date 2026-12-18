/* SPDX-License-Identifier: MIT */
#ifndef CARVE_PEOPLE_H
#define CARVE_PEOPLE_H

#include "base/git.h"

/*
 * The people for a trailer on commits, "Name <email>" each, once per
 * email. You come first where your name and email are set
 * (repo_committer_set), and you says whether you do. Then the authors of
 * the commits, then the people in the trailers of HEAD's last count
 * commits, the most frequent first, from one git log.
 */
#define TRAILER_PEOPLE_COMMITS 2000
int trailer_people(struct repo *r, size_t count, char *const *commits,
		   size_t ncommits, struct argv *out, bool *you);

#endif
