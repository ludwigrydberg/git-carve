/* SPDX-License-Identifier: MIT */
/*
 * The commits that last touched lines of HEAD, from git blame -M (and -C
 * with carve.absorbCopies): absorb's targets, and b in the f and t
 * pickers.
 */
#ifndef CARVE_BLAME_H
#define CARVE_BLAME_H

#include "base/git.h"

struct fdiff;

/* The lines of HEAD's file a hunk's target is blamed from. */
struct blame_range {
	int a, b;	   /* 0 when there is nothing to blame */
	struct strbuf ids; /* the distinct commits, one per line */
	int n;
};

/* The id of the lines blame_change with series finds published. */
#define BLAME_PUBLISHED "published"

/* A commit and how many of the blamed lines it last touched. */
struct blame_count {
	char *id;
	int n;
};

/*
 * The commits that last touched the lines of HEAD that a change of fd, a
 * diff against HEAD, is about. Those are the removed lines among the
 * selected ones (all when none is selected), for an added line the removed
 * ones of its block, and else the lines around the added ones, all from
 * one git blame -M of HEAD. Most lines first, and *nlines gets the number
 * of lines blamed. This is b in the f and t pickers. With series the
 * blame stops at published history, and its lines count as one commit
 * with the id BLAME_PUBLISHED.
 */
int blame_change(struct repo *r, const struct fdiff *fd, bool series,
		 struct blame_count **out, size_t *n, int *nlines);
void blame_counts_free(struct blame_count *v, size_t n);

/*
 * One git blame of path in HEAD for all ranges (-L each), every line's
 * commit counted in the ranges it lies in. -M follows lines moved in
 * the file; -C, lines from other files, with carve.absorbCopies (several
 * times slower on a big tree). With series the blame stops at published
 * history, whose lines come as BLAME_PUBLISHED.
 */
int blame_file(struct repo *r, const char *path, struct blame_range *v,
	       size_t n, bool series, struct blame_count **cnt, size_t *ncnt);

#endif
