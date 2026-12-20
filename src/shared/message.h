/* SPDX-License-Identifier: MIT */
#ifndef CARVE_MESSAGE_H
#define CARVE_MESSAGE_H

#include "base/git.h"

/* git's scissors line (after the comment character and a space) */
#define SCISSORS_LINE "------------------------ >8 ------------------------"

/* core.commentChar, '#' when it is "auto" or unset */
char commit_comment_char(struct repo *r);

/* The changed lines of patch (the first 20), indented, into note. */
void commit_note_patch(struct strbuf *note, const char *patch);

/* Message helpers (exposed for unit tests). */
char *change_id_of(const char *msg);
bool has_change_id(const char *msg);

void strip_change_id(const char *msg, struct strbuf *out);

/*
 * msg without its Reviewed-by, Acked-by and Tested-by lines. Their names
 * are added to dropped if it is not NULL, each once and separated by ", ".
 */
void strip_review_tags(const char *msg, struct strbuf *out,
		       struct strbuf *dropped);

/* The Signed-off-by lines of msg, each with its newline. */
void signoffs_of(const char *msg, struct strbuf *out);

/*
 * The editor template of a commit during a split. Every part keeps the
 * original's Signed-off-by lines, the one with keep_change_id keeps the
 * Change-Id, and none keeps the review tags. signoff, if not NULL, is a
 * "Signed-off-by" line for the templates of later commits. The first
 * commit gets it when it is committed.
 */
void split_template(const char *msg, bool first, bool keep_change_id,
		    char comment, const char *signoff, struct strbuf *out);

/*
 * carve.signoff, which signs off commits by default in the CLI and at
 * first in the TUI.
 */
bool config_signoff(struct repo *r);

/*
 * The subsystem prefix ("net: phy") the history of the staged files uses
 * most, or NULL when there is none or carve.suggestPrefix is false.
 */
char *suggest_prefix(struct repo *r);
/*
 * The same for the files paths from the history of rev: the first 50
 * count, and above 500 there is none.
 */
char *suggest_prefix_of(struct repo *r, const char *rev,
			const char *const *paths, size_t np);

/*
 * The commit message being written, kept while you stage (the TUI's
 * message pane): $GIT_DIR/CARVE_MESSAGE, per worktree like MERGE_MSG.
 * draft_read gives "" when there is none.
 */
#define DRAFT_FILE "CARVE_MESSAGE"
int draft_read(struct repo *r, struct strbuf *out);
int draft_write(struct repo *r, const char *text, size_t len);
void draft_remove(struct repo *r);
/*
 * The comment character of the draft. It is core.commentChar's unless
 * the draft was made from a message with a line starting with that, such
 * as #define. draft_set_comment_char keeps another one beside the draft
 * (CARVE_MESSAGE_CHAR). A new draft and draft_remove drop it.
 */
#define DRAFT_CHAR_SUFFIX "_CHAR"
char draft_comment_char(struct repo *r);
int draft_set_comment_char(struct repo *r, char cc);
/*
 * The comment character for text to edit as a message. It is
 * core.commentChar's, or else the first of those core.commentChar=auto
 * picks from that starts none of the lines of text. No line of the
 * message is then taken for a comment.
 */
char message_comment_char(struct repo *r, const char *text);
/*
 * After the commit rev is undone, its message as the one being written,
 * to commit with again, unless another one is being written.
 */
void draft_keep(struct repo *r, const char *rev);
/*
 * msg as git commit --cleanup=strip leaves it, without comment lines
 * (comment character c), without anything from a scissors line on, and
 * without trailing blank lines.
 */
void message_strip(const char *msg, char c, struct strbuf *out);
/*
 * msg as git commit leaves it, as git stripspace does: no line starting
 * with the comment character cc (none for 0, as with -m), no trailing
 * whitespace on a line, one empty line where there were more, none at the
 * start or the end.
 */
void message_cleanup(const char *msg, char cc, struct strbuf *out);
/* msg up to a scissors line of comment character cc, into out. */
void message_cut(const char *msg, char cc, struct strbuf *out);

/* The scissors line and what it means, as comment lines c. */
void add_scissors(struct strbuf *out, char c);
/*
 * The committer's "Signed-off-by: Name <email>" line (repo_committer_cfg,
 * without a git when the configuration has it), or NULL.
 */
char *signoff_line(struct repo *r);
/*
 * msg with the committer's Signed-off-by added, unless that exact trailer
 * is already there. git commit -s only looks at the last one.
 */
int add_signoff(struct repo *r, const char *msg, struct strbuf *out);
/*
 * msg added to sb with a newline at its end. The interpret-trailers of
 * older git (2.43) puts a trailer right after a last line without one,
 * where it becomes part of a one-line subject.
 */
void ended_line(struct strbuf *sb, const char *msg, size_t len);
/*
 * text (a message) with the Signed-off-by lines of orig added, each
 * unless it is there already.
 */
int add_signoffs(struct repo *r, const char *orig, struct strbuf *text);

#endif
