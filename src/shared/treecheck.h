/* SPDX-License-Identifier: MIT */
#ifndef CARVE_TREECHECK_H
#define CARVE_TREECHECK_H

#include "base/git.h"

/*
 * After the user resolved a conflict by hand, the tree want that the
 * operation what makes against the tree of HEAD. When they differ the
 * operation stops with its state kept and names the files: {abort} goes
 * back to the series before it, and {finish} again keeps this HEAD (and
 * only this one). Returns 0 to go on, else -1 with the error in r->err.
 * A want of NULL or "" checks nothing.
 */
int conflict_tree_ok(struct repo *r, const char *want, const char *what);

/*
 * The commits of range, replayed, against old_ids, the ones they were
 * made from (check_replayed). When they differ the operation stops with
 * its state kept, {abort} goes back and {finish} again keeps this HEAD.
 * Returns 0 to go on, else -1 with the error in r->err.
 */
int replay_ok(struct repo *r, const char *old_ids, const char *range);

#endif
