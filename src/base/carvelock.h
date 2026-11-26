/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CARVELOCK_H
#define CARVE_CARVELOCK_H

#include "base/git.h"

/*
 * The lock of the operations of git carve on a worktree,
 * $GIT_DIR/carve/lock: one operation at a time across the TUI, the CLI
 * and every git-carve-serve, so that their steps and undo entries never
 * interleave. carve_lock takes it for op. Held by another git carve that
 * still runs, it is refused after a short retry, saying who holds it; one
 * whose process is gone (on this host) is taken over with a warning.
 * Takes in one process nest, and carve_unlock gives back one.
 */
int carve_lock(struct repo *r, const char *op);
void carve_unlock(struct repo *r);

/*
 * The refusal: another git carve is at an operation. A pid that another
 * process took over since cannot be told apart without /proc, so the
 * refusal names the lock to remove when no git carve runs.
 */
#define CARVE_LOCKED_MSG                                              \
	"another git carve is at %s (pid %ld): try again, or remove " \
	"%s if no git carve runs"

#endif
