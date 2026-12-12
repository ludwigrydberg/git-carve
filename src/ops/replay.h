/* SPDX-License-Identifier: MIT */
#ifndef CARVE_REPLAY_H
#define CARVE_REPLAY_H

#include "base/git.h"
#include "shared/rewrite.h"

/* Commit c again with tree and parent, its author and message kept. */
int commit_again(struct repo *r, const struct cmeta *c, const char *tree,
		 const char *parent, struct strbuf *out);
/*
 * The commits of old..ref replayed onto onto, the new commit of ref in
 * out. Returns 1 on a conflict.
 */
int replay_ref(struct repo *r, const char *onto, const char *old,
	       const char *ref, struct strbuf *out);
/* replay_ref up to refs/heads/branch. */
int replay(struct repo *r, const char *onto, const char *old,
	   const char *branch, struct strbuf *out);
/*
 * The commits of old..branch, depth of them, replayed onto onto, as
 * replay. With none (old is the tip) the tip is onto.
 */
int replay_above(struct repo *r, const char *onto, const char *old, long depth,
		 const char *branch, struct strbuf *out);
/* Commit n of the first parents below tip (0 is tip), into out. */
int nth_parent(struct repo *r, const char *tip, long n, struct strbuf *out);

#endif
