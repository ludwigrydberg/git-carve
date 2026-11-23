/* SPDX-License-Identifier: MIT */
#ifndef CARVE_DIFFLOAD_H
#define CARVE_DIFFLOAD_H

#include "base/git.h"
#include "read/diff.h"
#include "base/spawn.h"

/* Loading diffs from git. */

/* How a diff is shown. Line operations work with any context. */
struct diff_opts {
	int context;	       /* -U<n> */
	bool function_context; /* -W */
	bool ignore_ws;	       /* -w, which makes the view read only */
	/*
	 * Loading (the TUI): git may be stopped early (struct run_limits).
	 * A load that was stopped gives no diff (*out NULL), and *stopped
	 * says why.
	 */
	struct run_limits lim;
	/*
	 * For the unstaged diff the caller knows path is in the index, or
	 * that it is untracked and is diffed with --no-index at once.
	 */
	bool in_index, untracked;
	/*
	 * load_diff_all and load_commit_diff_all leave out the files
	 * matching these patterns, as path_matches() reads them.
	 */
	char *const *exclude;
	size_t nexclude;
	/* load_diff_all diffs only these paths, when there are any. */
	char *const *only;
	size_t nonly;
};

/*
 * Pathspecs leaving out opts' exclude patterns and keeping opts' only
 * paths, with "--" first if there are any.
 */
void push_diff_excludes(struct argv *a, const struct diff_opts *opts);

#define DIFF_OPTS_INIT { .context = 3 }

/* The loading limits of opts, if not NULL, into ro. */
void diff_run_opts(const struct diff_opts *opts, struct run_opts *ro);

/* Whether the last load with opts was stopped early. */
bool diff_stopped(const struct diff_opts *opts);

/* Push -U<n>, -W and -w from opts, if not NULL, after push_diff_args(). */
void push_diff_opts(struct argv *a, const struct diff_opts *opts);

/* load_diff with display options, or the defaults for NULL. */
int load_diff_opts(struct repo *r, const char *path, bool cached,
		   const struct diff_opts *opts, struct fdiff **out);

/* The same against another index file (GIT_INDEX_FILE), path in it. */
int load_diff_index(struct repo *r, const char *index_file, const char *path,
		    bool cached, const struct diff_opts *opts,
		    struct fdiff **out);

/*
 * Load the unstaged (index -> worktree) or staged (HEAD -> index) diff of
 * one path. Untracked files get a /dev/null -> file diff. *out is NULL when
 * there are no changes.
 */
int load_diff(struct repo *r, const char *path, bool cached,
	      struct fdiff **out);

/* Whether path has an entry in the index. -1 on error. */
int path_in_index(struct repo *r, const char *path);

/* Whether path exists in the work tree (lstat). */
bool path_in_worktree(const char *path);

/* Size of the work-tree file (not followed if a link), -1 if absent. */
long worktree_size(const char *path);

/*
 * Whether path matches one of the patterns of carve.skipDiff, read as
 * .gitignore reads them. A pattern without a slash matches the file name
 * in any directory, and one with a slash matches the path from the top, a
 * leading slash dropped. Globs are those of fnmatch(3), *, ? and [...],
 * without **.
 */
bool path_matches(const char *path, char *const *pats, size_t n);

#endif
