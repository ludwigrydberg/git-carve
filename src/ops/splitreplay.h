/* SPDX-License-Identifier: MIT */
#ifndef CARVE_SPLITREPLAY_H
#define CARVE_SPLITREPLAY_H

#include "base/git.h"

#include <stdbool.h>

/* The commits the split made, from its base up to end, into out. */
void split_made(struct repo *r, const char *end, struct strbuf *out);
/* Whether the split is done and the commits above it are being replayed. */
bool split_replaying(struct repo *r);
/*
 * Replay the commits above the split (rebase --continue) and check their
 * trees, then forget the split. On a stop or a difference it stays, and
 * this goes on or keeps the result when called again. out, if given,
 * gets the commits the split made. 0 when done, else -1 with the error
 * in r->err.
 */
int split_replay(struct repo *r, struct strbuf *out);
/*
 * Back to the series before the split, while its replay runs or after.
 * Refused when the work tree has changes of yours, unless force.
 */
int split_replay_abort(struct repo *r, bool force);

#endif
