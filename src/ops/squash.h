/* SPDX-License-Identifier: MIT */
#ifndef CARVE_SQUASH_H
#define CARVE_SQUASH_H

#include "base/git.h"

/* Squashing the fixup!, amend! and squash! commits of the series. */
/* A commit of a squash's series. */
struct squash_commit {
	char *id;
	char *subject;
	char *body; /* amend!: the new message */
	int nparents;
	char kind;   /* 'f' fixup!, 'a' amend!, 's' squash!, 0 */
	long target; /* the index of its commit, or -1 for none */
};

/* What squash would do, the commits oldest first and the rebase's todo. */
struct squash_plan {
	struct squash_commit *c;
	size_t n;
	size_t first; /* the oldest commit changed */
	int nfix;     /* fixups squashed */
	int ntargets; /* into that many commits */
	struct strbuf todo;
	struct strbuf left; /* fixups without their commit, which stay */
	char *tip;
};

/*
 * Squash the fixup!, amend! and squash! commits of the series into their
 * commits, as git rebase --autosquash does, amend! too on any git. The
 * series is base..HEAD, by default @{upstream}..HEAD, or the last 200
 * commits without an upstream. squash_plan only looks. squash_run rewrites
 * and returns 0 when done, 1 when it stopped on a conflict and -1 when
 * nothing changed. The series' tree stays the same.
 */
int squash_plan(struct repo *r, const char *base, struct squash_plan *p);

int squash_run(struct repo *r, struct squash_plan *p);

void squash_plan_release(struct squash_plan *p);

/*
 * The plan as lines for people: each fixup and the commit it goes into,
 * and those that stay.
 */
void squash_describe(const struct squash_plan *p, struct strbuf *out);
/* "squashed N fixups into M commits", after squash_run. */
void squash_summary(const struct squash_plan *p, struct strbuf *out);

#endif
