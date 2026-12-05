/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CARVELOCK_H
#define CARVE_CARVELOCK_H

#include "base/git.h"

/*
 * The lock of the operations of git carve on a worktree,
 * $GIT_DIR/carve/lock: one operation at a time across the TUI, the CLI
 * and every git-carve-serve, so that their steps and undo entries never
 * interleave. carve_lock takes it for op. Held by another git carve that
 * still runs, it is refused after a short retry, saying who holds it. Its
 * holder also holds an fcntl lock on it, which the system gives back when
 * the process ends: the lock of one that crashed is taken over with a
 * warning. Takes in one process nest, and carve_unlock gives back one.
 */
int carve_lock(struct repo *r, const char *op);
void carve_unlock(struct repo *r);

/*
 * An index.lock git carve made itself, at lock, noted by its device,
 * inode, change time and size in the state directory until
 * index_lock_done. Noted again whenever it writes to it. A git carve
 * killed in between leaves it, and the one that takes over its lock
 * removes it while it is still that file as noted. A lock a git made
 * since, or one written after the last note, stays.
 */
int index_lock_mine(struct repo *r, const char *lock);
void index_lock_done(struct repo *r);

/*
 * The refusal: another git carve is at an operation. It names the lock
 * to remove when no git carve runs (a lock of an older git carve, without
 * fcntl, is looked for by its pid).
 */
#define CARVE_LOCKED_MSG                                              \
	"another git carve is at %s (pid %ld): try again, or remove " \
	"%s if no git carve runs"

#endif
