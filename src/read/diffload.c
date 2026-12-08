// SPDX-License-Identifier: MIT
/* Diffs from git, for one path or a few, with the options of the views. */
#include "read/diffload.h"
#include "base/spawn.h"
#include "base/catfile.h"
#include "base/indexfile.h"

#include <fnmatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int path_in_index(struct repo *r, const char *path)
{
	return index_entry_of(r, path, NULL);
}

bool path_in_worktree(const char *path)
{
	struct stat st;

	return lstat(path, &st) == 0;
}

long worktree_size(const char *path)
{
	struct stat st;

	return lstat(path, &st) == 0 ? (long)st.st_size : -1;
}

bool path_matches(const char *path, char *const *pats, size_t n)
{
	const char *base = strrchr(path, '/');
	size_t i;

	base = base ? base + 1 : path;
	for (i = 0; i < n; i++) {
		const char *p = pats[i];

		if (!*p)
			continue;
		/*
		 * with a slash the pattern is the whole path from the top,
		 * else the name
		 */
		if (strchr(p, '/')) {
			if (*p == '/')
				p++;
			if (!fnmatch(p, path, FNM_PATHNAME))
				return true;
		} else if (!fnmatch(p, base, 0)) {
			return true;
		}
	}
	return false;
}

int load_diff(struct repo *r, const char *path, bool cached, struct fdiff **out)
{
	return load_diff_opts(r, path, cached, NULL, out);
}

void diff_run_opts(const struct diff_opts *opts, struct run_opts *ro)
{
	if (!opts)
		return;
	ro->lim = opts->lim;
}

void push_diff_excludes(struct argv *a, const struct diff_opts *opts)
{
	struct strbuf sb = STRBUF_INIT;
	size_t i;

	if (!opts || (!opts->nexclude && !opts->nonly))
		return;
	argv_push(a, "--");
	for (i = 0; i < opts->nonly; i++) {
		sb_reset(&sb);
		sb_addf(&sb, ":(literal)%s", opts->only[i]);
		argv_push(a, sb.buf);
	}
	for (i = 0; i < opts->nexclude; i++) {
		const char *p = opts->exclude[i];

		if (!*p)
			continue;
		sb_reset(&sb);
		/* a name anywhere, or a path from the top */
		if (strchr(p, '/'))
			sb_addf(&sb, ":(exclude,glob)%s",
				*p == '/' ? p + 1 : p);
		else
			sb_addf(&sb, ":(exclude,glob)**/%s", p);
		argv_push(a, sb.buf);
	}
	sb_release(&sb);
}

bool diff_stopped(const struct diff_opts *opts)
{
	return opts && opts->lim.stopped && *opts->lim.stopped != RUN_DONE;
}

void push_diff_opts(struct argv *a, const struct diff_opts *opts)
{
	char u[24];

	if (!opts)
		return;
	/* after the -U3 of push_diff_args, where the last one wins */
	if (opts->context != 3) {
		snprintf(u, sizeof(u), "-U%d", opts->context);
		argv_push(a, u);
	}
	if (opts->function_context)
		argv_push(a, "-W");
	if (opts->ignore_ws)
		argv_push(a, "-w");
}

int load_diff_opts(struct repo *r, const char *path, bool cached,
		   const struct diff_opts *opts, struct fdiff **out)
{
	return load_diff_index(r, NULL, path, cached, opts, out);
}

/* One git diff of path into *out, NULL for no changes, as load_diff_index. */
static int run_diff(struct repo *r, const char *index_file, const char *path,
		    bool cached, bool no_index, const struct diff_opts *opts,
		    struct fdiff **out)
{
	struct strbuf o = STRBUF_INIT, e = STRBUF_INIT, perrb = STRBUF_INIT;
	const char *env[2] = { NULL, NULL };
	struct run_opts ro = { .env = env };
	struct strbuf env0 = STRBUF_INIT;
	struct fdiff *files = NULL;
	struct argv a = ARGV_INIT;
	size_t n = 0, i;
	int rc;

	/*
	 * No optional lock. A diff shown must not rewrite the index with
	 * the stat data git refreshed, or everything keyed by the index
	 * file (the diff cache, undo's states) would look changed.
	 */
	argv_pushl(&a, "--no-optional-locks", "--literal-pathspecs", NULL);
	push_diff_args(&a);
	push_diff_opts(&a, opts);
	if (cached)
		argv_push(&a, "--cached");
	if (no_index)
		argv_pushl(&a, "--no-index", "--", "/dev/null", path, NULL);
	else
		argv_pushl(&a, "--", path, NULL);
	diff_run_opts(opts, &ro);
	if (index_file) {
		sb_addf(&env0, "GIT_INDEX_FILE=%s", index_file);
		env[0] = env0.buf;
	}
	rc = run_git(&a, &ro, &o, &e);
	argv_clear(&a);
	if (diff_stopped(opts)) {
		rc = 0;
		goto out;
	}
	if (rc != 0 && !(no_index && rc == 1)) {
		git_fail(r, "git diff", &e);
		goto out;
	}
	rc = diff_parse(o.buf, o.len, &files, &n, &perrb);
	if (rc) {
		repo_err(r, "%s", perrb.buf);
		goto out;
	}
	if (n > 1) {
		rc = repo_err(r, "%s: unexpected multi-file diff", path);
		goto out;
	}
	if (n == 1) {
		*out = xmalloc(sizeof(**out));
		**out = files[0];
		/* -W can leave hunks without context too */
		(*out)->zero_context = opts && !opts->context;
		(*out)->view_only = opts && opts->ignore_ws;
		free(files);
		files = NULL;
		n = 0;
	}
	rc = 0;
out:
	for (i = 0; i < n; i++)
		fdiff_free(&files[i]);
	free(files);
	sb_release(&o);
	sb_release(&e);
	sb_release(&perrb);
	sb_release(&env0);
	return rc ? -1 : 0;
}

int load_diff_index(struct repo *r, const char *index_file, const char *path,
		    bool cached, const struct diff_opts *opts,
		    struct fdiff **out)
{
	int in;

	*out = NULL;
	if (opts && opts->untracked && !cached && !index_file &&
	    path_in_worktree(path))
		return run_diff(r, index_file, path, false, true, opts, out);
	/*
	 * The diff first, since a changed tracked file, the common case,
	 * needs no more. No diff means an untracked file (diffed with
	 * --no-index), a staged deletion, or no changes, and the index
	 * tells them apart.
	 */
	if (run_diff(r, index_file, path, cached, false, opts, out))
		return -1;
	if (*out || cached || index_file || (opts && opts->in_index) ||
	    diff_stopped(opts))
		return 0;
	in = path_in_index(r, path);
	if (in < 0)
		return -1;
	if (in)
		return 0;
	if (!path_in_worktree(path)) {
		struct strbuf spec = STRBUF_INIT;
		bool staged_rm;

		/*
		 * after git rm the deletion is staged and nothing is
		 * unstaged
		 */
		sb_addf(&spec, "HEAD:%s", path);
		staged_rm = !repo_rev_status(r, spec.buf);
		sb_release(&spec);
		return staged_rm ? 0 : repo_err(r, "%s: no such path", path);
	}
	return run_diff(r, index_file, path, false, true, opts, out);
}
