/* SPDX-License-Identifier: MIT */
#ifndef CARVE_TRAILER_H
#define CARVE_TRAILER_H

#include "base/git.h"

/*
 * Trailers added to the message being written or to commits of the
 * branch: the kinds of the trailer menu, the lines of each, and the
 * rewrite of commits whose messages change and nothing else.
 */

enum trailer_value {
	TV_SELF,   /* you, as git commit -s signs off */
	TV_PERSON, /* "Name <email>", offered from the history */
	TV_COMMIT, /* a commit, written as the kernel cites one */
	TV_TEXT,   /* a link or anything else */
};

struct trailer_kind {
	const char *token;
	enum trailer_value value;
};

/* The kinds of the trailer menu, in its order. */
extern const struct trailer_kind trailer_kinds[];
extern const size_t ntrailer_kinds;

/*
 * The lines of a trailer of kind token (any case) with value into lines:
 * your Signed-off-by for TV_SELF (value unused), the person's
 * Signed-off-by after a Co-developed-by, and for Fixes the commit value
 * as "Fixes: <12 hex> ("subject")".
 */
int trailer_lines(struct repo *r, const char *token, const char *value,
		  struct argv *lines);

/*
 * msg with lines added at the end of its trailer block (trailers.h), a
 * Co-developed-by right before its Signed-off-by. Returns whether it
 * changed.
 */
bool message_add_lines(const char *msg, size_t len, const struct argv *lines,
		       struct strbuf *out);

/* lines added to the message being written (draft_read), said in msg. */
int draft_add_lines(struct repo *r, const struct argv *lines,
		    struct strbuf *msg);

/*
 * lines added to the messages of the commits ids, first-parent commits of
 * HEAD on a branch, in one rewrite on trees without a rebase: the trees
 * stay, only the messages and the branch change, and the other lines of
 * the messages stay as they are. msg says what changed. Refused with a
 * merge in the way, with commit.gpgsign or while an operation is in
 * progress.
 */
int commits_add_lines(struct repo *r, const char *const *ids, size_t n,
		      const struct argv *lines, struct strbuf *msg);

/*
 * Your Signed-off-by on every commit of base..HEAD (first parents), or of
 * the series as series_revs has it for a NULL base, that has none, as
 * commits_add_lines adds it.
 */
int series_signoff(struct repo *r, const char *base, struct strbuf *msg);

/*
 * The people in the trailers of HEAD's last count commits, "Name
 * <email>", the most frequent first, from one git log.
 */
#define TRAILER_PEOPLE_COMMITS 2000
int trailer_people(struct repo *r, size_t count, struct argv *out);

#endif
