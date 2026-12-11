/* SPDX-License-Identifier: MIT */
#ifndef CARVE_REVS_H
#define CARVE_REVS_H

#include "base/git.h"

/* Questions about commits, HEAD and its upstream. */

/* HEAD's upstream by its full name (refs/remotes/origin/main), or NULL. */
char *repo_upstream(struct repo *r);
/*
 * The default branch of the remote as a full ref name, what
 * refs/remotes/origin/HEAD points at, or the HEAD of the only remote that
 * has one. NULL for none. Read from the ref files, without git.
 */
char *repo_remote_head(struct repo *r);

/*
 * HEAD for a title, from one git log. *line gets "abc1234 subject", or
 * NULL before the first commit, and *branch the branch, or NULL when
 * HEAD is detached.
 */
int repo_head_info(struct repo *r, char **branch, char **line);

/* rev as "abc1234 subject", the subject quoted if asked, or NULL. */
char *repo_commit_oneline(struct repo *r, const char *rev, bool quote);

/*
 * The newest n commits of rev that are not merges, one "<id> <short>
 * <subject>" line each. These are the commits a change can go into.
 */
int repo_recent_commits(struct repo *r, const char *rev, int n,
			struct strbuf *out);

/*
 * count first-parent commits from rev on, one line each with the id, the
 * parents, the branches (%D, full names), the trailer block (its lines
 * separated by \x1e) and "<short> <subject>", separated by \x1f. The branch except, if not NULL, is left out.
 */
int repo_first_parents(struct repo *r, const char *rev, size_t count,
		       const char *except, struct strbuf *out);

/*
 * One line in format for each commit of ids, in their order, from git
 * log --no-walk=unsorted. With n == 0 no git runs.
 */
int repo_log_commits(struct repo *r, const char *format, char *const *ids,
		     size_t n, struct strbuf *out);

const char *repo_empty_tree(struct repo *r);

/* The HEAD line, the configuration and the upstream, asked at startup. */
void repo_prefetch_startup(struct repo *r);

/*
 * A commit's message as it is stored, without the newline git log adds
 * after it, and its subject (the first paragraph on one line, or NULL if
 * rev is no commit).
 */
int repo_commit_message(struct repo *r, const char *rev, struct strbuf *out);

char *repo_commit_subject(struct repo *r, const char *rev);

/*
 * The index was just made from treeish by reset --mixed or read-tree.
 * Its tree is treeish's while the index file stays as it is now, and
 * undo needs no git write-tree for it.
 */
void repo_index_is(struct repo *r, const char *treeish);

/* Whether HEAD points to a commit (false on an unborn branch). */
bool have_head(struct repo *r);

/* The full id of rev (a commit), or NULL. */
char *resolve_commit(struct repo *r, const char *rev);

/* The parent of commit, NULL for a root commit. */
char *parent_of(struct repo *r, const char *commit);
/* The parents of a commit object (git cat-file commit), from its headers. */
void commit_parents(const char *obj, struct argv *out);

#endif
