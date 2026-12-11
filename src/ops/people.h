/* SPDX-License-Identifier: MIT */
#ifndef CARVE_PEOPLE_H
#define CARVE_PEOPLE_H

#include "base/git.h"

/*
 * The people in the trailers of HEAD's last count commits, "Name
 * <email>", the most frequent first, from one git log.
 */
#define TRAILER_PEOPLE_COMMITS 2000
int trailer_people(struct repo *r, size_t count, struct argv *out);

#endif
