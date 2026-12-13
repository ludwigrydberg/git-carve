/* SPDX-License-Identifier: MIT */
#ifndef CARVE_REBASE_H
#define CARVE_REBASE_H

#include "base/git.h"

/*
 * Check that commit is a non-merge ancestor of HEAD with no merges above
 * it, and that no operation is in progress. *full gets the full id.
 */
int check_series_commit(struct repo *r, const char *commit, char **full);

/* What rebase_start asks of the rebase besides its todo. */
enum rebase_flags {
	REBASE_AUTOSQUASH = 1 << 0,
	/* a commit that becomes empty is left out, where -i stops */
	REBASE_DROP_EMPTY = 1 << 1,
};

/*
 * git rebase -i onto base, or --root for NULL, with seq as the sequence
 * editor and quiet message editors. A NULL seq leaves git's todo as it is.
 * flags are of enum rebase_flags. Returns git's exit status, with its
 * stderr in err.
 */
int rebase_start(struct repo *r, const char *base, const char *seq,
		 unsigned int flags, struct strbuf *err);
/*
 * Start a rebase that stops at commit (edit), optionally with a break
 * right after break_after.
 */
int rebase_edit_at(struct repo *r, const char *commit, const char *break_after);

bool rebase_in_progress(struct repo *r);

/*
 * HEAD of the rebase in progress was rewritten from was to now, the same
 * commit with new parents. An edit stop's rebase-merge/amend then follows
 * it, and git rebase --continue amends staged changes into it as it would
 * have into was. Nothing changes when amend names another commit.
 */
int rebase_amend_follow(struct repo *r, const char *was, const char *now);

/* The commit the rebase in progress replays onto, or NULL. */
char *rebase_onto(struct repo *r);

/*
 * A rebase you started is in progress, not one of git carve's (a split of
 * an older commit, fixup-to, defer).
 */
bool foreign_rebase(struct repo *r);

/* The refusal for when a rebase that is not yours is in progress. */
#define SERIES_LIST_ERR "cannot list the commits of the series"
#define REBASE_BUSY_MSG "a rebase is in progress; finish or abort it first"
/* Why an operation that needs a rebase of its own waits for yours. */
#define YOUR_REBASE_MSG                                                 \
	"a rebase of yours is in progress: where it stops, split HEAD " \
	"(split) or move lines between the commits it replayed "        \
	"(move); the rest once the rebase is done"

/*
 * Where the rebase in progress is, as step of total. False when that is
 * unknown.
 */
bool rebase_step(struct repo *r, int *step, int *total);

/*
 * git rebase --continue (message editor suppressed). Returns 0 when the
 * rebase finished, 1 when it stopped again, -1 on error or when git did
 * not run to its end.
 */
int rebase_continue(struct repo *r);

int rebase_abort(struct repo *r);

int count_conflicts(struct repo *r);
/* What a step that conflicts left behind waits for. */
#define RESOLVE_FIRST_MSG "resolve the conflicts and stage the result first"

/*
 * After a replay the commits of range, oldest first, must have the trees
 * of old_ids, one id per line. Returns 0 when they do, -1 with the first
 * difference, and 1 when it cannot tell (old_ids is NULL or git fails).
 * The replay is done by then, and the error says what was not checked.
 */
int check_replayed(struct repo *r, const char *old_ids, const char *range);

/*
 * The series is the commits of HEAD that are not upstream yet. It ends at
 * HEAD's upstream, else at what the remote-tracking branches have. Pushes
 * the revisions for git log or rev-list onto a ("HEAD" and "^<upstream>",
 * or "HEAD --not --remotes") and returns 0. With neither an upstream nor a
 * remote-tracking branch it pushes "-n SERIES_MAX HEAD" and returns 1.
 * name, if not NULL, gets what to call the end, such as "origin/main" or
 * "pushed".
 */
#define SERIES_MAX 200
int series_revs(struct repo *r, struct argv *a, char **name);
/*
 * The first-parent commits of the series, newest first, one "<id> <short
 * id> <subject>\x1f<parents>\x1f<trailer block>" line each into out (the
 * trailers separated by \x1e), from one git log. base gets what
 * series_revs names its end, or NULL for the whole history.
 */
int series_list(struct repo *r, struct strbuf *out, char **base);
/*
 * n first-parent commits under the series that series_list gave as log,
 * as its lines into out (none under a root commit). One git log.
 */
int series_older(struct repo *r, const struct strbuf *log, int n,
		 struct strbuf *out);

/*
 * Where the series of tip ends without an upstream: at the default branch
 * of the remote (repo_remote_head), or above it at the newest
 * remote-tracking branch with a commit of someone else's since the end
 * below it. One with only your commits since then (by your committer
 * email) is a push of yours, such as a branch for CI, and the series goes
 * on below it. One git log. Returns the end, a commit id or a ref name,
 * *name what to call it and *count the first-parent commits above it, or
 * NULL without a default branch: the series then ends at every
 * remote-tracking branch.
 */
char *series_end(struct repo *r, const char *tip, char **name, long *count);
/*
 * How many first-parent commits of tip are not in base, or in no
 * remote-tracking branch when base is NULL. -1 when git cannot tell.
 */
long series_count(struct repo *r, const char *tip, const char *base);

/* rev-list --reverse range into out. */
int list_commits(struct repo *r, const char *range, struct strbuf *out);

/*
 * The operation in progress stopped at a conflict. It is noted in the
 * state, and the error says what to do. Returns 1.
 */
int rebase_stopped(struct repo *r, const char *what);
/*
 * Run "git rebase -i" from the target's parent with the given sequence
 * editor script, or keep the todo for NULL. Returns 0 when done, 1 when
 * stopped, or -1.
 */
int rebase_from(struct repo *r, const char *target, const char *seq,
		bool autosquash);

#endif
