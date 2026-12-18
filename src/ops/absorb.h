/* SPDX-License-Identifier: MIT */
/*
 * absorb moves every unstaged change block into the commit of the series
 * that last touched its lines, found with git blame -M (and -C with
 * carve.absorbCopies), using fixup-to's machinery. Blocks without one
 * clear target stay.
 */
#ifndef CARVE_ABSORB_H
#define CARVE_ABSORB_H

#include "base/git.h"

struct fdiff;

struct absorb_hunk {
	char *path;
	char *spec; /* its lines, as a selection (o5-7,n5-8) */
	int line; /* where it is, its first new-side line, else old-side line */
	int new_start, new_count; /* its work-tree lines (the -U0 hunk) */
	char *target;		  /* full commit id, or NULL */
	char *why;		  /* why it stays, when no target */
	char *body;		  /* its place and lines, to know it again */
};

/*
 * Plan the absorb over range, @{upstream}..HEAD for NULL. Nothing may be
 * staged. Hunks come in path and line order.
 */
int absorb_plan(struct repo *r, const char *range, struct absorb_hunk **out,
		size_t *n);
void absorb_plan_free(struct absorb_hunk *v, size_t n);
/*
 * One line per hunk, "path:line -> abc1234 subject" or "path:line stays:
 * why".
 */
void absorb_describe(struct repo *r, const struct absorb_hunk *v, size_t n,
		     struct strbuf *out);

/*
 * Do the plan absorb_plan made just before, with nothing changed since,
 * as every target's fixup in one rebase. Returns 0 when done, -1 on
 * errors, and 1 when it stopped on a conflict. Continue or abort that, and
 * absorb again for the rest. *moved counts the hunks moved.
 */
int absorb_apply_plan(struct repo *r, const char *range,
		      const struct absorb_hunk *plan, size_t n, int *moved);

#endif
