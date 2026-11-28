/* SPDX-License-Identifier: MIT */
#ifndef CARVE_READ_UNTRACKED_H
#define CARVE_READ_UNTRACKED_H
/*
 * The scan for untracked files in the background, which a frontend starts
 * after listing the tracked changes so that the first screen does not
 * wait for it (on a kernel tree it takes the longest).
 */
#include "base/git.h"
#include "base/spawn.h"
#include "read/status.h"

#include <stdbool.h>

struct untracked_scan {
	struct bg_proc bg;
	bool lsfiles; /* git ls-files -o, since git has no untracked cache */
	bool started; /* started, and its result not taken yet */
};

#define UNTRACKED_SCAN_INIT { .bg = { .fd = -1 } }

/* Whether untracked files are listed at all (carve.untrackedFiles not no). */
bool untracked_wanted(struct repo *r);
/* Start the scan, stopping one that runs. */
int untracked_scan_start(struct repo *r, struct untracked_scan *s);
static inline bool untracked_scan_running(const struct untracked_scan *s)
{
	return bg_running(&s->bg);
}
/* Read what is there: 1 when it finished, 0 while it runs, -1. */
int untracked_scan_pump(struct untracked_scan *s);
/*
 * The untracked files the finished scan found, sorted by path, and the
 * scan released. Returns -1 when it failed or was cut short.
 */
int untracked_scan_take(struct untracked_scan *s, struct file_status **out,
			size_t *n);
void untracked_scan_stop(struct untracked_scan *s);

#endif
