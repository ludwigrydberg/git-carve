/* SPDX-License-Identifier: MIT */
#ifndef CARVE_SIGNOFF_H
#define CARVE_SIGNOFF_H

#include "base/git.h"

/*
 * Your Signed-off-by on every commit of base..HEAD (first parents), or of
 * the series as series_revs has it for a NULL base, that has none. One
 * rewrite on trees without a rebase: the trees stay, only the messages
 * and the branch change, and the other lines of the messages stay as they
 * are. msg says how many were
 * signed off. Refused with a merge in the series, with commit.gpgsign or
 * while an operation is in progress.
 */
int series_signoff(struct repo *r, const char *base, struct strbuf *msg);

#endif
