/* SPDX-License-Identifier: MIT */
#ifndef CARVE_LINEMAP_H
#define CARVE_LINEMAP_H

#include "base/git.h"
#include "read/diff.h"

/* Mapping lines between a diff and its files. */

/*
 * The old-side line of new-side line x in the -U0 diff m (NULL when
 * nothing changed), or -1 if x itself was changed.
 */
int fdiff_map_line(const struct fdiff *m, int x);

/*
 * The new-side line of old-side line x in the -U0 diff m (NULL when
 * nothing changed). For a changed line it is the first line of what
 * replaced it, or the line before when it was only removed.
 */
int fdiff_follow_line(const struct fdiff *m, int x);

/*
 * The work-tree line of line x of path in rev, through fdiff_follow_line,
 * or x itself when that cannot be worked out.
 */
int worktree_line(struct repo *r, const char *rev, const char *path, int x);

/* The first line fd adds, or where its first hunk removes, from 1. */
int fdiff_first_line(const struct fdiff *fd);

/*
 * The first line the work tree changes in path (from its unstaged diff,
 * else the staged one), 1 without changes. -1 with a message in r->err
 * when the work tree has no such file.
 */
int worktree_first_line(struct repo *r, const char *path, int *line);

/* Where a line of a commit is in the work tree. */
struct wt_place {
	char *path; /* the work-tree name, renames followed */
	int line;   /* through fdiff_follow_line */
	bool moved; /* the line changed since, line is the nearest one */
};

/* What the status line says when wt_place's moved is set. */
#define PLACE_MOVED_MSG \
	"the line changed since the commit: opened at the nearest"

/*
 * Where line x of path in rev is in the work tree, with one git diff:
 * of path when the work tree has it, else of the renames since rev.
 * Returns 0 with out set (out->path to free), else -1 with a message in
 * r->err, also when the file is gone from the work tree.
 */
int worktree_place(struct repo *r, const char *rev, const char *path, int x,
		   struct wt_place *out);

/*
 * The order in which partial operations walk a hunk's lines, as h->nlines
 * indices into h->lines. Git prints a change block as all its removals
 * followed by all its additions. They are paired up in order (-a +A -b
 * +B), and taking one pair keeps its place. Staging a->A out of "-a -b +A
 * +B" must give "A b", not "b A". Leftovers of the longer side follow.
 */
size_t hunk_order(const struct hunk *h, size_t *order);

/* The line x of h is paired with (as hunk_order pairs them), or -1. */
long dline_partner(const struct hunk *h, size_t x);

/*
 * The changed middle of two paired lines, extended to whole words, as
 * [start, aend) of a and [start, bend) of b. False when they have too
 * little in common for it to help, or nothing differs.
 */
bool change_span(const char *a, size_t alen, const char *b, size_t blen,
		 size_t *start, size_t *aend, size_t *bend);

#endif
