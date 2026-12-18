/* SPDX-License-Identifier: MIT */
#ifndef CARVE_TXN_H
#define CARVE_TXN_H

#include "base/git.h"
#include "change/snapshot.h"

/*
 * A change of the index as one step, all or nothing. txn_begin copies the
 * index to a private file of this transaction and points GIT_INDEX_FILE
 * at it, so the steps of the operation (git apply, add, update-index)
 * change the copy. txn_commit makes the copy the index, but only when
 * the index is still what the transaction started from: a change another
 * git made meanwhile is never overwritten, the operation is refused. It
 * leaves in r what the undo entry needs (txn_before, txn_after). txn_abort
 * throws the copy away and the index is as it was, with what other gits
 * wrote. Either of them ends the transaction.
 */
/* The refusal of an operation when another git wrote the index. */
#define INDEX_CHANGED_MSG \
	"the index was changed by another git meanwhile: nothing done"

struct txn {
	struct index_copy start;
	char *priv; /* the private index, "<index>.carve-<pid>-XXXXXX" */
	char *env;  /* GIT_INDEX_FILE before, if it was set */
	bool had_env;
};

#define TXN_INIT { INDEX_COPY_INIT, NULL, NULL, false }

int txn_begin(struct repo *r, struct txn *t);
int txn_commit(struct repo *r, struct txn *t);
void txn_abort(struct repo *r, struct txn *t);
/*
 * Take back the transaction that published last while r->txn_keep was
 * set: its index before becomes the index again, but only while the index
 * is what it published. Else what another git did since stays and this
 * fails saying so.
 */
int txn_revert(struct repo *r);
/*
 * What the caller staged in a kept transaction (txn_keep) unstaged again,
 * as if nothing had happened: the transaction taken back while the index
 * is what it left. r->err stays as it was, a failure is a warning.
 */
void txn_unstage_ours(struct repo *r);
/*
 * After the caller staged lines in a kept transaction: 0 when they went
 * onto clean, the index it checked, else they are unstaged again and it
 * fails, as another git staged something meanwhile that would go into a
 * commit with them.
 */
int txn_check_staged(struct repo *r, const struct index_copy *clean);
/*
 * The tree of the index the last kept transaction published, from a copy
 * of it: the index itself is not written (a write-tree there would change
 * its bytes). NULL without one.
 */
char *txn_made_tree(struct repo *r);
/*
 * Point GIT_INDEX_FILE at a private copy of the index the operation is
 * bound to (repo_index_bound), for the gits that read what is staged, so
 * that another git's index meanwhile does not get in; txn_abort ends it.
 * 1, with nothing done, when there is no bound index.
 */
int txn_begin_bound(struct repo *r, struct txn *t);
/*
 * The tree of the index t began from, while t is going: the tree undo
 * found for it, else the one from its tree cache, else write-tree of the
 * copy. NULL when it has conflicts.
 */
char *txn_start_tree(struct repo *r, const struct txn *t);

#endif
