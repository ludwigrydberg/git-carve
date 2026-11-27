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

/*
 * Amend head with what is staged, as git commit --amend --no-edit makes
 * it (its parents, author and message, the staged tree), but without
 * hooks and all or nothing: the tree from a transaction's copy (when the
 * caller's staging was a kept one, exactly what it published), HEAD
 * moved from head only, the index published after, and HEAD moved back
 * from the commit made when that fails. *made is the commit, and r's
 * op_head too, for the undo entry.
 */
int commit_amend_owned(struct repo *r, const char *head, char **made);

#endif
