// SPDX-License-Identifier: MIT
/*
 * The diffs of every changed file at once, for search, read only as far as
 * a file can match.
 */
#include "read/diffscan.h"
#include "read/diffload.h"
#include "base/spawn.h"
#include "base/catfile.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Seconds since an arbitrary start. */
static double now_s(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/*
 * Whether a key waits on the terminal. Keys typed in the first 300 ms are
 * typed ahead and do not count, as for a git that run_git stops.
 */
static bool key_waiting(double since)
{
	struct pollfd p = { .fd = STDIN_FILENO, .events = POLLIN };

	return now_s() - since > 0.3 && poll(&p, 1, 0) > 0 &&
	       (p.revents & POLLIN);
}

/* A changed file of diff_paths_matching, and whether pat is in it. */
struct scan_file {
	const char *path, *path2; /* path2: the new path of a rename */
	char ooid[65], noid[65];
	bool hit;
};

/* What the cat-file answers of diff_paths_matching go through. */
struct scan {
	struct scan_file *f;
	size_t *of; /* the file of each object asked for */
	const char *pat;
	const struct diff_opts *opts;
	double start;
	bool cancelled;
};

static bool is_null_oid(const char *oid)
{
	return strspn(oid, "0") == strlen(oid);
}

/* Whether the scan should stop for a key, and if so it says why. */
static bool scan_cancel(struct scan *sc, size_t i)
{
	if (!sc->opts || !sc->opts->lim.cancel_on_tty || i % 64 ||
	    !key_waiting(sc->start))
		return false;
	if (sc->opts->lim.stopped)
		*sc->opts->lim.stopped = RUN_CANCELLED;
	sc->cancelled = true;
	return true;
}

/* One blob from cat-file. A blob that cannot be read counts as a hit. */
static bool scan_blob(void *ctx, size_t i, const char *data, size_t len)
{
	struct scan *sc = ctx;
	struct scan_file *f = &sc->f[sc->of[i]];

	if (scan_cancel(sc, i))
		return false;
	if (!f->hit)
		f->hit = !data || smart_match(data, len, sc->pat);
	return true;
}

/*
 * Whether the work-tree file holds pat. A missing file is an empty side,
 * and one that cannot be read counts as a hit.
 */
static bool worktree_has(struct repo *r, const char *path, const char *pat,
			 struct strbuf *buf)
{
	struct strbuf full = STRBUF_INIT;
	bool yes = true;
	struct stat st;

	sb_reset(buf);
	sb_addf(&full, "%s/%s", r->top, path);
	if (lstat(full.buf, &st))
		yes = false;
	else if (S_ISREG(st.st_mode) && !read_file(full.buf, buf))
		yes = smart_match(sb_str(buf), buf->len, pat);
	sb_release(&full);
	return yes;
}

/* The files of git diff --raw -z output, which they point into. */
static size_t parse_raw(const struct strbuf *o, struct scan_file **out)
{
	const char *p = sb_str(o), *end = p + o->len;
	size_t n = 0, alloc = 0;

	*out = NULL;
	/* ":<mode> <mode> <oid> <oid> <status>\0<path>\0[<path>\0]" */
	while (p < end && *p == ':') {
		const char *st = p, *status;
		char omode[8], nmode[8];
		struct scan_file *f;

		ALLOC_GROW(*out, n + 1, alloc);
		f = &(*out)[n];
		memset(f, 0, sizeof(*f));
		p += strlen(p) + 1;
		if (p >= end || sscanf(st, ":%7s %7s %64s %64s", omode, nmode,
				       f->ooid, f->noid) != 4)
			break;
		status = strrchr(st, ' ');
		status = status ? status + 1 : "";
		f->path = p;
		p += strlen(p) + 1;
		if ((*status == 'R' || *status == 'C') && p < end) {
			f->path2 = p;
			p += strlen(p) + 1;
		}
		/* a submodule or a conflict, the diff decides */
		f->hit = !strcmp(omode, "160000") || !strcmp(nmode, "160000") ||
			 *status == 'U';
		n++;
	}
	return n;
}

int diff_paths_matching(struct repo *r, bool cached, const char *pat,
			const struct diff_opts *opts, struct argv *paths)
{
	struct strbuf o = STRBUF_INIT, e = STRBUF_INIT, buf = STRBUF_INIT;
	struct scan sc = { .pat = pat, .opts = opts, .start = now_s() };
	struct run_opts ro = { 0 };
	struct argv a = ARGV_INIT;
	size_t n = 0, nobj = 0, i;
	char **oids = NULL;
	int rc;

	argv_pushl(&a, "--no-optional-locks", GIT_PLAIN, "diff", "--raw", "-z",
		   "--no-abbrev", "--no-ext-diff", NULL);
	if (cached)
		argv_push(&a, "--cached");
	push_diff_excludes(&a, opts);
	diff_run_opts(opts, &ro);
	rc = run_git(&a, &ro, &o, &e);
	argv_clear(&a);
	if (diff_stopped(opts)) {
		rc = 0;
		goto out;
	}
	if (rc) {
		git_fail(r, "git diff --raw", &e);
		goto out;
	}
	n = parse_raw(&o, &sc.f);
	oids = xcalloc(2 * n + 1, sizeof(*oids));
	sc.of = xcalloc(2 * n + 1, sizeof(*sc.of));
	/* the work tree first, it needs no git */
	for (i = 0; i < n && !scan_cancel(&sc, i + 1); i++) {
		struct scan_file *f = &sc.f[i];

		if (!f->hit && is_null_oid(f->noid))
			f->hit = worktree_has(r, f->path2 ? f->path2 : f->path,
					      pat, &buf);
	}
	/* then the blobs, the new sides first */
	for (i = 0; i < n; i++)
		if (!sc.f[i].hit && !is_null_oid(sc.f[i].noid)) {
			sc.of[nobj] = i;
			oids[nobj++] = sc.f[i].noid;
		}
	for (i = 0; i < n; i++)
		if (!sc.f[i].hit && !is_null_oid(sc.f[i].ooid)) {
			sc.of[nobj] = i;
			oids[nobj++] = sc.f[i].ooid;
		}
	if (!sc.cancelled && repo_cat_each(r, oids, nobj, scan_blob, &sc))
		rc = repo_err(r, "git cat-file went away while searching");
	for (i = 0; !sc.cancelled && i < n; i++) {
		if (!sc.f[i].hit)
			continue;
		argv_push(paths, sc.f[i].path);
		if (sc.f[i].path2)
			argv_push(paths, sc.f[i].path2);
	}
out:
	free(sc.f);
	free(sc.of);
	free(oids);
	sb_release(&o);
	sb_release(&e);
	sb_release(&buf);
	return rc ? -1 : 0;
}

int load_diff_all(struct repo *r, bool cached, const struct diff_opts *opts,
		  struct fdiff **out, size_t *n)
{
	struct strbuf o = STRBUF_INIT, e = STRBUF_INIT, perrb = STRBUF_INIT;
	struct run_opts ro = { 0 };
	struct argv a = ARGV_INIT;
	int rc;

	*out = NULL;
	*n = 0;
	/*
	 * No index.lock, since a diff of every file may be stopped at any
	 * moment by a key or too many lines, even while it writes the
	 * index.
	 */
	argv_push(&a, "--no-optional-locks");
	push_diff_args(&a);
	push_diff_opts(&a, opts);
	if (cached)
		argv_push(&a, "--cached");
	push_diff_excludes(&a, opts);
	diff_run_opts(opts, &ro);
	rc = run_git(&a, &ro, &o, &e);
	argv_clear(&a);
	if (diff_stopped(opts))
		rc = 0;
	else if (rc)
		git_fail(r, "git diff", &e);
	else if (diff_parse(o.buf, o.len, out, n, &perrb))
		rc = repo_err(r, "%s", perrb.buf);
	sb_release(&o);
	sb_release(&e);
	sb_release(&perrb);
	return rc ? -1 : 0;
}
