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
	char *cid;  /* its Change-Id, NULL for none */
	int nparents;
	char kind;   /* 'f' fixup!, 'a' amend!, 's' squash!, 0 */
	long target; /* the index of its commit, or -1 for none */
	int msg;     /* amend!: the number of its message file, in the todo */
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
	char *msg; /* squash into: the message of the result, or NULL */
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
 * The commits of the series into p (base..HEAD, or the Series pane's range
 * with base NULL), oldest first, with p->tip. One git.
 */
int squash_list(struct repo *r, const char *base, struct squash_plan *p);

/* The index of the commit id (whole) in p, or -1. */
long squash_index(const struct squash_plan *p, const char *id);

#define NOT_IN_SERIES "%.7s is not a commit of the series"
/*
 * Rebase the series from commit first with todo, after the operation has
 * written its state (op, target, tip and expect-tree for a tree kept).
 * flags are rebase_start's. The work tree is saved and put back. A stop
 * says what stopped.
 * Returns as squash_run.
 */
int todo_rebase(struct repo *r, const char *first, const struct strbuf *todo,
		unsigned int flags, const char *what);

/*
 * The plan as lines for people: each fixup and the commit it goes into,
 * and those that stay.
 */
void squash_describe(const struct squash_plan *p, struct strbuf *out);
/* "squashed N fixups into M commits", after squash_run. */
void squash_summary(const struct squash_plan *p, struct strbuf *out);

/*
 * Squash the commits ids (n of them, any order) into target, an older
 * commit of the series, for squash_run. They leave their places and
 * follow target as fixups, and the commits between are replayed in order.
 * The result has msg as its message, or target's with msg NULL. Refused
 * for a commit not newer than target or not in the series, and for a
 * merge from target on. One git for the ids, one for the series.
 */
int squash_into_plan(struct repo *r, const char *target, const char *const *ids,
		     size_t n, const char *msg, struct squash_plan *p);
/*
 * The messages of the target and of the commits squashed into it, in the
 * order of the series and a blank line between, for a message of the
 * result made of all of them. One git.
 */
int squash_into_message(struct repo *r, const struct squash_plan *p,
			struct strbuf *out);
/* The message of the result of the plan becomes msg (NULL: the target's). */
void squash_into_set_message(struct repo *r, struct squash_plan *p,
			     const char *msg);
/* "squashed N commits into <id> <subject>", after squash_run. */
void squash_into_summary(const struct squash_plan *p, struct strbuf *out);

#endif
