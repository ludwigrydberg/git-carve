/* SPDX-License-Identifier: MIT */
#ifndef CARVE_OPS_ASK_H
#define CARVE_OPS_ASK_H
/*
 * The questions git carve asks before an operation that is not lightly
 * taken back, and what it says when the answer is no. Every frontend asks
 * these (the TUI in its status line, git-carve-serve in its answer for
 * the editor to ask), so that they ask the same at the same time. A
 * question names a key only in ASK_UNDOES, at its end, as {undo} for the
 * frontend to put its own key in. The rest is shown as it is, since a
 * path or a subject in it may hold {undo} too.
 */
#include "base/git.h"
#include "ops/squash.h"

#include <stdbool.h>

/* The end of a question about what undo takes back. */
#define ASK_UNDOES " ({undo} undoes it)"

/* More files than this are staged or unstaged only after asking. */
#define BULK_ASK 100

/*
 * The commit rev as the questions name it, 1a2b3c4 "subject" (quote) with
 * abbrev characters of its id, which a frontend may know (0: as git log
 * abbreviates, which costs a git).
 */
char *ask_commit(struct repo *r, const char *rev, int abbrev, bool quote);
/* Split HEAD, or the older commit with its commits above. */
void ask_split(struct repo *r, const char *older, int abbrev, struct strbuf *q);
/* Give up the split in progress. */
void ask_split_abort(struct repo *r, struct strbuf *q);
/* The abort refused (why): forget the split, or discard the changes. */
void ask_split_abort_force(const char *why, struct strbuf *q);
#define ASK_SERIES_ABORT "Abort and restore the series as it was?"
/* Lines into a commit during a split: only the one below it. */
void ask_split_fixup(struct repo *r, int abbrev, struct strbuf *q);
/* Stage or unstage n files (filtered: those that match the filter). */
bool ask_bulk(size_t n, bool unstage, bool filtered, struct strbuf *q);
/* Throw away n changed lines, or all unstaged changes of a file. */
void ask_discard_lines(size_t n, struct strbuf *q);
void ask_discard_file(const char *path, const char *from, bool untracked,
		      struct strbuf *q);
void ask_remove(const char *path, struct strbuf *q);
void ask_ignore(const char *path, struct strbuf *q);
/* Take a side of every conflict of path. */
void ask_take_side(bool theirs, const char *path, struct strbuf *q);
/* Take lines out of a commit and the work tree (one: a single line). */
void ask_drop(bool one, struct strbuf *q);
/* Undo although things moved on since: why, as undo refused. */
void ask_undo_force(const char *why, struct strbuf *q);
/*
 * Keep the HEAD that the check after a conflict stopped at, whose tree
 * differs from what the operation should make (shared/treecheck.h)?
 * False when no result waits for that.
 */
bool ask_keep(struct repo *r, struct strbuf *q);
#define KEEP_DECLINED "not kept: {abort} goes back to the series before it"
/* Squash the fixups of the plan. */
void ask_squash(struct repo *r, const struct squash_plan *p, struct strbuf *q);
/*
 * Whether to tidy the trailers of the commits of preview (commits_tidy's,
 * a "<id> <subject>" line for each and its new block indented), with it.
 */
void ask_tidy(const struct strbuf *preview, struct strbuf *q);
/* Squash into: all the messages in the editor, or the target's kept. */
#define ASK_SQUASH_MESSAGE                                          \
	"Edit all the messages together? (no: keep the message of " \
	"the commit squashed into)"
/*
 * A move stopped on a conflict, in the commit its lines go into or a later
 * one: resolve it now?
 */
#define ASK_MOVE_CONFLICT                                               \
	"The change conflicts with a commit of the series. Resolve it " \
	"now? (n: give it up, nothing changes)"
#define MOVE_CONFLICT_KEPT \
	"resolve the conflict, stage it, then {finish} goes on ({abort} gives up)"
#define MOVE_CONFLICT_GIVEN_UP "given up: nothing changed"

/* an operation waits for the one in progress */
#define BUSY_FIRST \
	"finish ({finish}) or abort ({abort}) what is in progress first"

/* a commit of the Series pane below its divider */
#define PUBLISHED_ROW "%.7s is published (%s): git carve does not rewrite it"

/* Files left behind by an interrupted operation (ops/gc.h). */
#define ASK_CLEAN_LEFTOVERS \
	"An interrupted operation left files behind. Clean them up?"
/* Quit while something is in progress. */
#define ASK_QUIT_IN_PROGRESS \
	"An operation is in progress; quit anyway? (it stays in progress)"

/* How many changed lines a selection (n12,o7,n20-22) names. */
size_t sel_lines(const char *spec);
/*
 * What a move of lines into a commit takes, for its picker, its question
 * and its result, the same in every frontend: "what is staged", "2 lines
 * of a.c", "all changes of a.c", "the changes of 3 files" (lines of some,
 * all of others). lines counts the changed lines chosen, whole the files
 * taken whole, of nfiles files, path the one when nfiles is 1.
 */
void move_scope(struct strbuf *out, bool staged, size_t lines, size_t whole,
		const char *path, size_t nfiles);

/* What a rewrite does, for the question before it. */
#define REWRITE_OUT "Take the lines out of"
#define REWRITE_DROP "Drop the lines, from the work tree too, of"
#define REWRITE_MOVE "Move the lines of"
#define REWRITE_REWORD "Reword"
#define REWRITE_EDIT "Edit the lines of"
#define REWRITE_SIGNOFF "Add your Signed-off-by to"
#define REWRITE_TRAILER "Add the trailer to"
#define REWRITE_AMEND "Amend"

/*
 * A row of the list under a rewrite question about more commits than it
 * names: the commit of line ("<id> <subject>"), marked * when chosen,
 * else "(only a new id)".
 */
void ask_rewrite_row(const char *line, bool chosen, struct strbuf *out);
/* The most commits a rewrite question names by their subjects. */
#define REWRITE_NAMED 3
/*
 * The question before a rewrite: what the commit ids[0] or n commits,
 * with their subjects subjs (n of them, NULL or one NULL for unknown)
 * when there are at most REWRITE_NAMED, and how many get new ids (count,
 * 0 if unknown). Each of ids starts with the commit's id, and a subject
 * two commits share comes with it.
 */
void ask_rewrite_text(const char *what, const char *const *ids,
		      const char *const *subjs, size_t n, long count,
		      struct strbuf *q);
/*
 * Before what (such as "Amend") rewrites HEAD alone, when a remote branch
 * that carve.rewritableRemote names has it: the question naming it.
 */
bool ask_rewrite_head(struct repo *r, const char *what, struct strbuf *q);

/*
 * A rewrite of commits ids, and of also if not NULL (the commit lines go
 * into), or with kept of the commits above also only (a new commit
 * after it).
 */
struct rewrite {
	const char *what;
	const char *const *ids;
	size_t n;
	const char *also;
	bool kept;
	/* asks for HEAD alone too, unlike an amend (sign-off, trailer) */
	bool head_asks;
	/* the commits squashed into ids[0], named by the question */
	const char *const *from;
	size_t nfrom;
};

/*
 * The start of the question of squashing the n commits ids (subjects
 * subjs, a NULL unknown) into another: the one by its id and subject,
 * more by their count.
 */
void ask_squash_what(const char *const *ids, const char *const *subjs, size_t n,
		     struct strbuf *what);
/* After it, where n is more than one: a row for each commit squashed. */
void ask_squash_rows(const char *const *ids, const char *const *subjs, size_t n,
		     struct strbuf *q);

/*
 * ask_rewrite_text for w, with one git log. False, and no question,
 * when only HEAD changes or an id is not of the series, which the
 * rewrite refuses itself. For more commits than it names, a line of
 * ask_rewrite_row follows for each commit that gets a new id.
 */
bool ask_rewrite_commits(struct repo *r, const struct rewrite *w,
			 struct strbuf *q);
#endif
