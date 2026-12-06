/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CATFILE_H
#define CARVE_CATFILE_H

#include <sys/types.h>

#include "base/git.h"

/*
 * Objects read through git cat-file --batch and --batch-check, which run
 * alongside instead of a git per question.
 */

/* The blob oid added to out, read through the running cat-file. */
int read_blob(struct repo *r, const char *oid, struct strbuf *out);

/*
 * The object id rev names, as git rev-parse -q --verify gives it for "HEAD",
 * "X^{tree}" or "HEAD:path", or NULL when it names none. The cat-file running
 * alongside answers without a process per question. cat-file reads the index,
 * the configuration and the reflogs only once, and ":path", "@{u}" and "@{1}"
 * go to git rev-parse instead.
 */
char *repo_rev(struct repo *r, const char *rev);
/* The tree of rev (rev^{tree}), as repo_rev. */
char *repo_tree(struct repo *r, const char *rev);

/* The size of the object rev names, or -1 if none. */
long repo_size(struct repo *r, const char *rev);

/* 0 when rev names an object and 1 when not, like an exit status. */
int repo_rev_status(struct repo *r, const char *rev);

/*
 * The object rev names, added to out, and its type ("commit", "blob")
 * in type if it is not NULL, which needs 16 bytes. Returns 0, or -1 when
 * there is no such object. One git cat-file --batch answers them all.
 */
int repo_cat(struct repo *r, const char *rev, struct strbuf *out, char *type);

/*
 * Each of the n objects oids names, given to fn with its index in oids,
 * or with NULL when there is none. The requests go to git cat-file in
 * batches, and the answers stream back without a round trip per object.
 * fn returns false to stop. Returns -1 when git went away.
 */
int repo_cat_each(struct repo *r, char *const *oids, size_t n,
		  bool (*fn)(void *ctx, size_t i, const char *data, size_t len),
		  void *ctx);
/*
 * The process of the --batch-check worker, 0 when none runs: for a test
 * that kills it to see it started again, without pkill.
 */
pid_t repo_cat_check_pid(struct repo *r);

#endif
