/* SPDX-License-Identifier: MIT */
#ifndef CARVE_OPS_H
#define CARVE_OPS_H

#include "base/git.h"

/*
 * Continue or abort the operation in progress that a rebase drives, a
 * move, fixup-to, defer or squash.
 */
int op_continue(struct repo *r);
/*
 * op_continue that keeps the HEAD a check stopped at ({keep}). Fails when
 * no HEAD waits to be kept.
 */
int op_continue_keep(struct repo *r);
int op_abort(struct repo *r);
/*
 * The status line of what is in progress, a split or an operation a
 * rebase drives, or nothing when there is none.
 */
void op_status_line(struct repo *r, struct strbuf *out);
/* The keys of a split and of a move as the status line names them. */
#define SPLIT_KEYS "{finish}: finish  {abort}: abort"
#define OP_KEYS "{finish}: continue  {abort}: abort"
/* The keys of what is in progress, or NULL (nothing, a rebase not ours). */
const char *op_status_keys(struct repo *r);

#endif
