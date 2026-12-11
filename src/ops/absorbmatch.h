/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ABSORBMATCH_H
#define CARVE_ABSORBMATCH_H

#include "ops/absorb.h"

struct hunk;

/* The lines of a -U0 hunk, which absorb_hunk.body keeps. */
char *absorb_hunk_body(const struct hunk *hk);
/* The selection of a -U0 hunk, such as "o5-7,n5-8". */
char *absorb_hunk_spec(const struct hunk *hk);
/*
 * The selections of target's planned blocks in fd, the work tree's -U0
 * diff of one file now, into spec. *count counts the blocks found.
 */
void absorb_target_spec(const struct absorb_hunk *v, size_t n,
			const char *target, const struct fdiff *fd,
			struct strbuf *spec, int *count);
/*
 * Every block of plan v with a target is in fds as it was planned, else
 * -1 with the error that files changed since.
 */
int absorb_plan_holds(struct repo *r, const struct absorb_hunk *v, size_t n,
		      char **targets, size_t nt, const struct fdiff *fds,
		      size_t nf);

#endif
