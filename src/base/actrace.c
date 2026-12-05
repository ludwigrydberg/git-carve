// SPDX-License-Identifier: MIT
/* The trace of one action, its times and the gits it ran (actrace.h). */
#include "base/actrace.h"
#include "base/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define PARENT_SID "GIT_TRACE2_PARENT_SID"

static long long mono_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static long long cpu_us(const struct rusage *u)
{
	return (long long)(u->ru_utime.tv_sec + u->ru_stime.tv_sec) * 1000000 +
	       u->ru_utime.tv_usec + u->ru_stime.tv_usec;
}

void action_begin(struct action_trace *t)
{
	const char *file = getenv("GIT_CARVE_TRACE"), *old;

	memset(t, 0, sizeof(*t));
	if (!file || !*file)
		return;
	t->on = true;
	t->t0_us = mono_us();
	snprintf(t->sid, sizeof(t->sid), "carve-%ld-%lld", (long)getpid(),
		 t->t0_us);
	old = getenv(PARENT_SID);
	t->old_sid = old ? xstrdup(old) : NULL;
	setenv(PARENT_SID, t->sid, 1);
	getrusage(RUSAGE_SELF, &t->self);
	getrusage(RUSAGE_CHILDREN, &t->kids);
}

void action_end(struct action_trace *t, const char *name)
{
	struct rusage self, kids;
	const char *file, *p;
	long long wall;
	FILE *f;

	if (!t->on)
		return;
	t->on = false;
	wall = mono_us() - t->t0_us;
	getrusage(RUSAGE_SELF, &self);
	getrusage(RUSAGE_CHILDREN, &kids);
	if (t->old_sid)
		setenv(PARENT_SID, t->old_sid, 1);
	else
		unsetenv(PARENT_SID);
	free(t->old_sid);
	t->old_sid = NULL;
	/* only now, as setenv and unsetenv may move what getenv gave */
	file = getenv("GIT_CARVE_TRACE");
	f = file && *file ? fopen(file, "a") : NULL;
	if (!f)
		return;
	/* the name as one word, as the line is words */
	fputs("action ", f);
	for (p = name && *name ? name : "?"; *p; p++)
		fputc(*p == ' ' || *p == '\n' || *p == '\t' ? '_' : *p, f);
	fprintf(f, " %.1fms cpu %.1fms git-cpu %.1fms sid %s\n",
		(double)wall / 1000.0,
		(double)(cpu_us(&self) - cpu_us(&t->self)) / 1000.0,
		(double)(cpu_us(&kids) - cpu_us(&t->kids)) / 1000.0, t->sid);
	fclose(f);
}
