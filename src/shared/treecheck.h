/* SPDX-License-Identifier: MIT */
#ifndef CARVE_TREECHECK_H
#define CARVE_TREECHECK_H

#include "base/git.h"

/*
 * After the user resolved a conflict by hand, the tree want that the
 * operation what makes against the tree of HEAD. When they differ the
 * operation stops with its state kept and names the files: {abort} goes
 * back to the series before it, and only {keep} (keep_result) keeps this
 * HEAD. A continue without it checks again. A want of NULL or "", a tree
 * that cannot be known, stops the same way. Returns 0 to go on, else -1
 * with the error in r->err.
 */
int conflict_tree_ok(struct repo *r, const char *want, const char *what);

/*
 * The commits of range, replayed, against old_ids, the ones they were
 * made from (check_replayed). When they differ the operation stops with
 * its state kept, {abort} goes back and only {keep} keeps this HEAD. When
 * git could not check them it stops too, with no keep: {finish} checks
 * again. Returns 0 to go on, else -1 with the error in r->err.
 */
int replay_ok(struct repo *r, const char *old_ids, const char *range);

/*
 * The question for a HEAD that a check stopped and that waits for the
 * user to keep it, as a frontend asks it ("keep HEAD ...?"), or NULL.
 */
char *keep_question(struct repo *r);

/*
 * Keep the HEAD that waits (keep_question): the next continue takes it.
 * Returns 0, or -1 when none waits, with the error in r->err.
 */
int keep_result(struct repo *r);

#endif
