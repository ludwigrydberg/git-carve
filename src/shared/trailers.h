/* SPDX-License-Identifier: MIT */
#ifndef CARVE_TRAILERS_H
#define CARVE_TRAILERS_H

#include "base/util.h"

#include <stdbool.h>
#include <stddef.h>

/*
 * The trailer block of a commit message by git's rules (trailer.c), in C so
 * that a series is read and changed without a git per commit. tests/unit
 * checks it against git interpret-trailers.
 */

/* A line of the block: a trailer (token set) or text (token NULL). */
struct trailer {
	char *token; /* as written, without the separator and spaces */
	char *value; /* continuation lines joined by one space, trimmed */
	size_t at;   /* where its first line starts in the message */
	size_t len;  /* its lines there, continuations and newline included */
};

struct trailers {
	/* the block in the message, start == end when there is none */
	size_t start, end;
	struct trailer *t;
	size_t n;
};

/* The trailer block of msg (len bytes, comment lines start with #). */
void trailers_parse(const char *msg, size_t len, struct trailers *out);
void trailers_release(struct trailers *t);

/*
 * msg with the trailer line ("Token: value") added at the end of its
 * block, or in a new block after a blank line, unless the block has that
 * trailer already (git interpret-trailers --if-exists addIfDifferent).
 * The other lines stay as they are, as with git commit -s, where git
 * interpret-trailers writes every trailer anew. Returns whether it was
 * added.
 */
bool trailers_add(const char *msg, size_t len, const char *line,
		  struct strbuf *out);

/*
 * msg with first right before the trailer second, as the kernel wants a
 * Co-developed-by before the Signed-off-by of the same person: before
 * second where the block has it, else both at the end as trailers_add
 * adds them. Nothing when the block has first already. Returns whether
 * anything was added.
 */
bool trailers_add_pair(const char *msg, size_t len, const char *first,
		       const char *second, struct strbuf *out);

/* The value of the first Change-Id of msg's block into id, if any. */
bool trailers_change_id(const char *msg, size_t len, struct strbuf *id);

/*
 * msg with id as its only Change-Id, at the end of its trailer block:
 * every Gerrit Change-Id line goes from every paragraph, as messages
 * joined by a squash bring theirs along. msg itself for an empty id.
 */
void message_keep_change_id(const char *msg, const char *id,
			    struct strbuf *out);

/*
 * The order trailers_tidy puts trailers in, as the kernel's tip tree
 * documents it (maintainer-tip.rst), * for those not named.
 */
#define TRAILER_ORDER                                            \
	"Fixes,Reported-by,Closes,Suggested-by,Co-developed-by," \
	"Signed-off-by,Tested-by,Reviewed-by,Acked-by,Cc,Link,*"

/*
 * msg with its trailer block tidied into out: in order (a comma separated
 * list of tokens, any case, * for the others, NULL for TRAILER_ORDER),
 * the same trailer once, each Co-developed-by followed by the
 * Signed-off-by of the same person (added if missing), the Signed-off-by
 * me last and Change-Id after it. Trailers of the same rank keep their
 * order, so a chain of Signed-off-by stays as it was, and text in the
 * block goes first. Returns whether anything changed.
 */
bool trailers_tidy(const char *msg, size_t len, const char *me,
		   const char *order, struct strbuf *out);

/* What may be wrong with a commit's trailers, for the Series pane. */
enum {
	TR_NO_SIGNOFF = 1 << 0, /* no Signed-off-by of yours */
	TR_CODEV = 1 << 1, /* Co-developed-by without its Signed-off-by next */
	TR_DUPLICATE = 1 << 2, /* the same trailer twice */
	TR_TEXT = 1 << 3,      /* text in the block (no blank line before it) */
	TR_CHANGE_IDS = 1 << 4, /* two different Change-Ids */
};

/*
 * The problems of block, a commit's block as git log's
 * %(trailers:unfold,separator=%x1e) gives it, for the sign-off line me
 * ("Signed-off-by: Name <mail>").
 */
unsigned trailers_problems(const char *block, const char *me);
/*
 * bad without TR_NO_SIGNOFF unless signs: a missing Signed-off-by counts
 * where the series has yours on another commit or carve.signoff is set,
 * not in projects that do not sign off.
 */
unsigned trailers_shown(unsigned bad, bool signs);
/* The first of the problems bad, in words, "" for none. */
const char *trailers_what(unsigned bad);

#endif
