/* SPDX-License-Identifier: MIT */
#ifndef CARVE_SPAWN_H
#define CARVE_SPAWN_H

#include <sys/types.h>

#include "base/util.h"

/*
 * Running processes, the only module that starts them. It knows nothing of
 * the repository, and git.c builds its questions to git on it.
 */

enum run_stop { RUN_DONE, RUN_LIMIT, RUN_CANCELLED };

/*
 * Stop a git early by killing it, and say why in *stopped. It stops after
 * max_lines lines of output (0 for no limit), or with cancel_on_tty when a
 * key is waiting on stdin after 300 ms. The key stays there to be read,
 * and keys typed ahead do not stop a quick run. key_stops, if set, says
 * whether the waiting key stops it, and when it does not the run goes on
 * to the end without looking at the terminal again. progress, if set, gets the
 * bytes read until then after every megabyte, and every 300 ms while
 * nothing comes.
 */
struct run_limits {
	size_t max_lines;
	bool cancel_on_tty;
	bool (*key_stops)(void);
	void (*progress)(void *ctx, size_t bytes);
	void *progress_ctx;
	enum run_stop *stopped;
};

struct run_opts {
	const char *in; /* stdin data, NULL for /dev/null */
	size_t inlen;
	const char *const *env; /* extra "K=V" entries, NULL ended */
	/*
	 * Inherit stdin, stdout and stderr. With errb, stderr still reaches
	 * the terminal and its last TEE_KEEP bytes are kept in errb too.
	 */
	bool tty;
	struct run_limits lim;
};

/*
 * Spawn argv[0] (looked up in PATH). Captures stdout into *out and stderr
 * into *errb (either may be NULL to discard). Returns the exit status, or
 * -1 if the program could not be run. Killed children return 128 + signal.
 */
int run_cmd(const char *const *argv, const struct run_opts *o,
	    struct strbuf *out, struct strbuf *errb);

/*
 * Whether a directory of PATH has a git to run, found without running one,
 * to tell a git gone (its disk unmounted) from one that failed.
 */
bool git_in_path(void);

/* Like run_cmd() but prepends "git". */
int run_git(const struct argv *args, const struct run_opts *o,
	    struct strbuf *out, struct strbuf *errb);

/*
 * A git running in the background, such as the scan for untracked files.
 * Its stdin and stderr are /dev/null, and its output collects in out
 * without blocking the caller.
 */
struct bg_proc {
	pid_t pid;
	int fd;
	struct strbuf out;
	int status; /* exit status once finished */
};

int bg_start(struct bg_proc *bp, const struct argv *args);

/* Read what is there. Returns 1 when it finished, 0 while it runs, or -1. */
int bg_pump(struct bg_proc *bp);

/* Stop it if running and release everything. */
void bg_stop(struct bg_proc *bp);

/* Wait until it finished. Returns as bg_pump does. */
int bg_wait(struct bg_proc *bp);
static inline bool bg_running(const struct bg_proc *bp)
{
	return bp->pid > 0;
}

/*
 * Start argv[0] (looked up in PATH) with a pipe to its stdin in *in and one
 * from its stdout in *out, and its stderr on /dev/null, for a process that
 * answers questions while git carve runs. Other children do not inherit
 * the pipes. Returns 0, or -1 when it could not start.
 */
int spawn_pipes(const char *const *argv, pid_t *pid, int *in, int *out);

#endif
