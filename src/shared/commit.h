/* SPDX-License-Identifier: MIT */
#ifndef CARVE_COMMIT_H
#define CARVE_COMMIT_H

#include "base/git.h"

/* Running git commit, outside what a split adds to it. */

struct commit_opts {
	const char *message; /* -m */
	const char *file;    /* -F */
	bool amend;
	bool quiet;   /* pass -q to git commit */
	bool signoff; /* add Signed-off-by unless already there */
	/*
	 * With the editor, why this commit, as comment lines below the
	 * message instead of git's status. In a rebase or a carve git's
	 * status describes git's steps, not yours.
	 */
	const char *note;
	/*
	 * Leave git's status out of the editor. With thousands of changed
	 * files it is a huge buffer and seconds of git, and the TUI shows
	 * the state anyway.
	 */
	bool no_status;
	/*
	 * HEAD is checked as not published, at the stop of an operation
	 * that checked it before its rebase (continue checks it again).
	 */
	bool checked;
};

/*
 * How git commit gets the message. MSG_FILE (-F or -m) takes it as it is.
 * MSG_EDIT_FILE (-F -e, or -m -e) fills the editor and accepts it
 * unchanged. MSG_TEMPLATE (-t) keeps leading blank lines, which -F strips,
 * and aborts when left unedited. With no message at all git opens an empty
 * editor, where -s is safe since there is nothing to duplicate.
 */
enum msg_mode { MSG_FILE, MSG_EDIT_FILE, MSG_TEMPLATE };

/* git commit as o and mode ask, with the message in file if not NULL. */
int commit_run(struct repo *r, const struct commit_opts *o, const char *file,
	       enum msg_mode mode);
/*
 * A commit outside a split, plain or an amend. Without a message the editor
 * starts from the subsystem prefix the staged files' history suggests.
 */
int commit_plain(struct repo *r, const struct commit_opts *o);
#define EMPTY_MESSAGE "the message is empty: nothing done"
/*
 * text in the editor (COMMIT_EDITMSG), as git commit -e has it, into out
 * as you left it. With scissors (git commit --cleanup=scissors)
 * everything from the scissors line on goes and comment lines above it
 * stay, else comment lines go.
 */
int commit_edit(struct repo *r, const char *text, bool scissors,
		struct strbuf *out);
/*
 * The message commit_plain would commit for a new commit with o, made
 * without git commit: o->message signed off when o->signoff, or with
 * prefix or o->note the editor on its template (an unedited one refused
 * as git refuses it), or the editor on nothing but the sign-off. An empty
 * message is refused.
 */
int commit_message(struct repo *r, const struct commit_opts *o,
		   const char *prefix, struct strbuf *out);

/*
 * Amend head with what is staged, by git commit --amend --no-edit (hooks,
 * signing, notes and encodings as git has them), all or nothing: on a
 * transaction's copy of the index, which must be the image the caller
 * bound (txn_keep or index_bound) when it did; HEAD checked to be head
 * before, and the amend's parents to be head's after, else another git
 * moved HEAD during the amend, which is not supported: it stops and says
 * where HEAD is, and leaves it (CONTRIBUTING, other writers); then (when
 * given) the caller's step with the commit made, and the index published
 * last, with HEAD moved back from the commit made when either fails.
 * *made is the commit, and r's op_head and op_index too, for the undo
 * entry.
 */
int commit_amend_owned(struct repo *r, const char *head,
		       int (*then)(struct repo *r, const char *made, void *ctx),
		       void *ctx, char **made);

#endif
