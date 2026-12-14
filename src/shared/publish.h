/* SPDX-License-Identifier: MIT */
#ifndef CARVE_PUBLISH_H
#define CARVE_PUBLISH_H

#include "base/git.h"

/*
 * Published history, which git carve never rewrites: every commit a tag
 * or a remote-tracking branch has, unless all the remote branches that
 * have it match a carve.rewritableRemote pattern (such as origin/ci/x).
 * Tags and the remote's default branch always count. Everything below a
 * published commit is published too, so the oldest commit a rewrite
 * changes decides.
 */

/* The refs of published history, to give after --not to rev-list or log. */
void publish_args(struct repo *r, struct argv *a);

/*
 * Refuses (-1, with the error naming a tag or branch) when tip has a
 * published commit that base has not (base NULL: any), and when that
 * cannot be told.
 */
int publish_refuse(struct repo *r, const char *base, const char *tip);

/* publish_refuse for one commit and those above it up to HEAD. */
int publish_refuse_from(struct repo *r, const char *commit);

/*
 * What to call the published commit: a tag or remote branch at it,
 * else "published". One git log.
 */
char *publish_name_at(struct repo *r, const char *commit);

/*
 * The remote branch a carve.rewritableRemote pattern lets git carve
 * rewrite that has commit (such as origin/ci/x), or NULL. No git without
 * a pattern, else one rev-list, and a for-each-ref when a remote has it.
 */
char *publish_rewritable_at(struct repo *r, const char *commit);
#endif
