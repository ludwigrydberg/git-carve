/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ACTRACE_H
#define CARVE_ACTRACE_H

#include <stdbool.h>
#include <sys/resource.h>

/*
 * The trace of one action (a command, a request, a key) for the KPIs and
 * make profile. With GIT_CARVE_TRACE set, action_end adds a line to that
 * file after the lines of the gits the action ran:
 *
 *	action <name> <wall>ms cpu <ms> git-cpu <ms> sid <sid>
 *
 * cpu is the user and system time of git carve itself and git-cpu that of
 * the gits it waited for. Every git started in between gets <sid> as the
 * start of its trace2 session id (GIT_TRACE2_PARENT_SID), which ties
 * git's own trace (GIT_TRACE2_EVENT) to the action. Nothing happens
 * without GIT_CARVE_TRACE, and it costs one getenv.
 */
struct action_trace {
	bool on;
	long long t0_us;
	struct rusage self, kids;
	char sid[64];
	char *old_sid;
};

void action_begin(struct action_trace *t);
/* name: what the action was, known by its end */
void action_end(struct action_trace *t, const char *name);

#endif
