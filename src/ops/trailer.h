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
	TV_PERSON, /* "Name <email>", you and the people of the history */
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
 * Whether s is a person, "Name <local@domain>": a name, then one address
 * in brackets that ends it, with something on both sides of its one @ and
 * no spaces or brackets in it.
 */
bool trailer_person_ok(const char *s);
/* The refusal of a value that is not a person, with the kind and value. */
#define TRAILER_NOT_PERSON "%s takes Name <email>, not '%s'"

/*
 * The lines of a trailer of kind token (any case) with value into lines:
 * your Signed-off-by for Signed-off-by without a value, the person's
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
 * Your Signed-off-by on the commits ids that lack it, as gt adds it in the
 * Series pane: only those messages change, and the commits above them get
 * new ids. msg says which were signed off.
 */
int commits_signoff(struct repo *r, const char *const *ids, size_t n,
		    struct strbuf *msg);
/*
 * Of the n commits ids, those whose message adding lines changes, as
 * commits_add_lines would, into out in their order: what a question
 * before it names. A commit that has them already is left out.
 */
int commits_lines_wanted(struct repo *r, const char *const *ids, size_t n,
			 const struct argv *lines, struct argv *out);
/* The same for your Signed-off-by, as commits_signoff adds it. */
int commits_signoff_wanted(struct repo *r, const char *const *ids, size_t n,
			   struct argv *out);

/*
 * The trailer blocks tidied (trailers_tidy, in the order of
 * carve.trailerOrder, your Signed-off-by last): of msg into out
 * (message_tidy, returns whether it changed), of the message being
 * written (draft_tidy), of the commits ids as commits_add_lines changes
 * them (commits_tidy). With preview the new blocks of the commits that
 * would change go there and nothing changes.
 */
bool message_tidy(struct repo *r, const char *msg, size_t len,
		  struct strbuf *out);
int draft_tidy(struct repo *r, struct strbuf *msg);
int commits_tidy(struct repo *r, const char *const *ids, size_t n,
		 struct strbuf *preview, struct strbuf *msg);

#endif
