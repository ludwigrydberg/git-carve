/* SPDX-License-Identifier: MIT */
/*
 * Undo. Every command that changes the index or HEAD runs between
 * undo_begin() and undo_end(), and a change becomes one entry.
 * refs/worktree/carve/undo/<seq> points to a commit whose tree is the
 * index before the change and whose parent is HEAD before it, which makes
 * git gc keep what undo needs. The message records the state after the
 * change, which must still hold for undo.
 *
 * Operations that span several commands (split, or fixup-to and defer
 * stopped at a conflict) keep their starting state in
 * refs/worktree/carve/undo-pending and become one entry when they end.
 * Entries made in between are folded into it. Undo touches the work tree
 * only for commands that change it (discard). Their files are saved in the
 * entry, as a second parent, and put back.
 */
#ifndef CARVE_UNDO_H
#define CARVE_UNDO_H

#include <stdbool.h>

#include "base/git.h"
#include "shared/optable.h"
#include "ops/undo_entry.h"

#define UNDO_REFS "refs/worktree/carve/undo/"
#define UNDO_PENDING "refs/worktree/carve/undo-pending"

/*
 * Add the work-tree files paths (relative to the top) to st. With write
 * their content goes into the object database, for a "before" state.
 */
int undo_capture_files(struct repo *r, struct undo_state *st,
		       const char *const *paths, size_t n, bool write);
bool undo_state_equal(const struct undo_state *a, const struct undo_state *b);

/*
 * Around a command. begin captures the state, which is harmless when the
 * command then fails or changes nothing, and end records what changed.
 * Errors in end are reported as warnings, never as the command's failure.
 */
int undo_begin(struct repo *r, struct undo_state *before, const char *op);
/*
 * Between undo_begin and undo_end of an operation that changes only the
 * index: undo_txn_expect before it runs, so that its transaction
 * (change/txn.h) knows the index undo saw, and undo_txn_take after it, so
 * that the entry starts from the index the transaction began from. The
 * entry's after state is then what the transaction published. Forget
 * them with repo_txn_forget after undo_end. undo_txn_take is false (and
 * warns) when there is no entry to record: the transaction began on an
 * index with conflicts, which has no tree.
 */
void undo_txn_expect(struct repo *r, const struct undo_state *before,
		     const char *op);
bool undo_txn_take(struct repo *r, struct undo_state *before);
/*
 * Which of the n paths the index has as intent-to-add (git diff-files
 * shows them as added), one git for all, into ita.
 */
int undo_ita_paths(struct repo *r, const char *const *paths, size_t n,
		   bool *ita);
/*
 * Taking a side of a conflict in path. The index then has unmerged
 * entries, which no tree can hold, and the entry keeps the file and the
 * path's index entries from before and after.
 */
int undo_conflict_begin(struct repo *r, struct undo_state *before,
			const char *path);
void undo_conflict_end(struct repo *r, struct undo_state *before,
		       const char *path);
/* With r->undo_what set by the operation, that stands for what. */
void undo_end(struct repo *r, struct undo_state *before, const char *op,
	      const char *what);

/*
 * Run fn(r, arg) as operation id between undo_begin and undo_end: one
 * entry named after it, with what. An operation that changes the work
 * tree has its files paths (relative to the top) saved first, and nothing
 * runs when they cannot be. An operation that fails with r->untouched
 * set changed nothing and gets no entry. An operation without undo just
 * runs. The
 * frontends that run one operation per request (the CLI, git-carve-serve)
 * share this.
 */
int undo_run(struct repo *r, enum op_id id, const char *const *paths, size_t n,
	     const char *what, int (*fn)(struct repo *r, void *arg), void *arg);

/*
 * With r->undo_defer (the TUI), the entries of commands that change only
 * the index (stage, unstage) are kept in r, and undo_flush writes them
 * together. That happens when the keyboard is idle, before any other
 * command is recorded, before undo itself, and on exit. Each is still one
 * entry.
 */
bool undo_queued(const struct repo *r);
int undo_flush(struct repo *r);

/* Entries, oldest first. */
int undo_list(struct repo *r, struct undo_entry **out, size_t *n);

/*
 * Revert the newest entry. Refuses when HEAD or the index changed since
 * it was recorded, unless force. *done (if given) describes what was
 * undone.
 */
int undo_last(struct repo *r, bool force, struct strbuf *done);

/*
 * For git carve gc, fold the steps of an operation that ended without git
 * carve noticing, and drop the entries beyond carve.undoLimit. Without act
 * it only says what it would do, in out.
 */
int undo_gc(struct repo *r, bool act, struct strbuf *out);

/* What the TUI says when an action could not be recorded. */
#define UNDO_FAILED_MSG "could not record for undo: %s"

#endif
