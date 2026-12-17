// SPDX-License-Identifier: MIT
#include "base/git.h"
#include "base/spawn.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define NOT_A_WORK_TREE_MSG "not inside a git work tree"

int repo_err(struct repo *r, const char *fmt, ...)
{
	va_list ap;

	sb_reset(&r->err);
	sb_reset(&r->err_detail);
	va_start(ap, fmt);
	sb_vaddf(&r->err, fmt, ap);
	va_end(ap);
	return -1;
}

const char *repo_err_text(const struct repo *r)
{
	if (!git_in_path())
		return "cannot run git: there is no git in PATH (on a disk that "
		       "is gone?)";
	return r->err.len ? r->err.buf : "failed";
}

bool ref_is(struct repo *r, const char *ref, const char *oid)
{
	struct strbuf out = STRBUF_INIT, e = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	bool is;
	int rc;

	argv_pushl(&a, "rev-parse", "-q", "--verify", ref, NULL);
	rc = git_argv(r, &a, &out, &e);
	sb_rtrim(&out);
	is = oid ? !rc && !strcmp(sb_str(&out), oid) : rc == 1;
	argv_clear(&a);
	sb_release(&out);
	sb_release(&e);
	return is;
}

int git_ref_delete(struct repo *r, const char *ref, bool quiet)
{
	int rc = quiet ? git_status_of(r, "update-ref", "-d", ref, NULL) :
			 git_quiet(r, "update-ref", "-d", ref, NULL);

	return rc && !ref_is(r, ref, NULL) ? -1 : 0;
}

int repo_git_gone(struct repo *r, int rc)
{
	if (rc || git_in_path())
		return rc;
	return repo_err(r, "%s", repo_err_text(r));
}

void repo_status_paths(struct repo *r, const char *const *paths, size_t n)
{
	size_t i;

	argv_clear(&r->status_paths);
	for (i = 0; i < n; i++)
		argv_push(&r->status_paths, paths[i]);
	r->status_paths_set = true;
}

void repo_on_release(struct repo *r, void (*fn)(struct repo *r))
{
	size_t i;

	for (i = 0; i < r->nrelease; i++)
		if (r->release[i] == fn)
			return;
	if (r->nrelease == sizeof(r->release) / sizeof(r->release[0]))
		die("too many caches in struct repo");
	r->release[r->nrelease++] = fn;
}

void repo_err_detail(struct repo *r, const struct strbuf *out)
{
	const char *s = sb_str(out);
	size_t len = out->len;

	while (len && (s[len - 1] == '\n' || s[len - 1] == ' '))
		len--;
	sb_reset(&r->err_detail);
	sb_add(&r->err_detail, s, len);
}

void repo_warn(struct repo *r, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	sb_vaddf(&r->warn, fmt, ap);
	va_end(ap);
	sb_addch(&r->warn, '\n');
}

const char *const git_quiet_editor[] = { GIT_EDITOR_QUIET, NULL };

int git_fail(struct repo *r, const char *what, const struct strbuf *errb)
{
	const char *s = sb_str(errb), *nl;

	/* Prefer the first "error:"/"fatal:" line, else the first line. */
	const char *e = strstr(s, "error: ");
	const char *f = strstr(s, "fatal: ");

	if (f && (!e || f < e))
		e = f;
	if (e)
		s = e;
	while (*s == '\n')
		s++;
	nl = strchr(s, '\n');
	if (!*s)
		return repo_err(r, "%s failed", what);
	return repo_err(r, "%s: %.*s", what,
			nl ? (int)(nl - s) : (int)strlen(s), s);
}

static int vgit_env(struct repo *r, const char *const *env, const char *in,
		    size_t inlen, struct strbuf *out, bool record, va_list ap)
{
	struct run_opts o = { .in = in, .inlen = inlen, .env = env };
	struct strbuf errb = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	const char *s;
	int rc;

	while ((s = va_arg(ap, const char *)))
		argv_push(&a, s);
	if (in || env)
		rc = run_git(&a, &o, out, &errb);
	else
		rc = git_argv(r, &a, out, record ? &errb : NULL);
	if (rc && record) {
		struct strbuf what = STRBUF_INIT;

		sb_addf(&what, "git %s", a.n ? a.v[0] : "");
		git_fail(r, what.buf, &errb);
		sb_release(&what);
	}
	sb_release(&errb);
	argv_clear(&a);
	return rc;
}

static int vgit(struct repo *r, const char *in, size_t inlen,
		struct strbuf *out, bool record, va_list ap)
{
	return vgit_env(r, NULL, in, inlen, out, record, ap);
}

int git_env(struct repo *r, const char *const *env, struct strbuf *out, ...)
{
	va_list ap;
	int rc;

	va_start(ap, out);
	rc = vgit_env(r, env, NULL, 0, out, true, ap);
	va_end(ap);
	return rc;
}

int git_out(struct repo *r, struct strbuf *out, ...)
{
	va_list ap;
	int rc;

	va_start(ap, out);
	rc = vgit(r, NULL, 0, out, true, ap);
	va_end(ap);
	return rc;
}

int git_quiet(struct repo *r, ...)
{
	va_list ap;
	int rc;

	va_start(ap, r);
	rc = vgit(r, NULL, 0, NULL, true, ap);
	va_end(ap);
	return rc;
}

int git_status_of(struct repo *r, ...)
{
	va_list ap;
	int rc;

	va_start(ap, r);
	rc = vgit(r, NULL, 0, NULL, false, ap);
	va_end(ap);
	return rc;
}

int git_in(struct repo *r, const char *in, size_t inlen, struct strbuf *out,
	   ...)
{
	va_list ap;
	int rc;

	va_start(ap, out);
	rc = vgit(r, in ? in : "", in ? inlen : 0, out, true, ap);
	va_end(ap);
	return rc;
}

char *git_line(struct repo *r, ...)
{
	struct strbuf out = STRBUF_INIT;
	char *nl, *res;
	va_list ap;
	int rc;

	va_start(ap, r);
	rc = vgit(r, NULL, 0, &out, false, ap);
	va_end(ap);
	if (rc || !out.len) {
		sb_release(&out);
		return NULL;
	}
	nl = strchr(out.buf, '\n');
	if (nl)
		*nl = '\0';
	res = xstrdup(out.buf);
	sb_release(&out);
	return res;
}

void push_diff_args(struct argv *a)
{
	argv_pushl(a, GIT_PLAIN, "-c", "diff.noprefix=false", "-c",
		   "diff.mnemonicPrefix=false", "diff", "--no-color",
		   "--no-ext-diff", "--no-textconv", "--src-prefix=a/",
		   "--dst-prefix=b/", "-U3", NULL);
}

/* The --git-path names git carve asks for, all answered at repo_open. */
static const char *const known_paths[] = {
	"rebase-merge",
	"rebase-apply",
	"rebase-merge/done",
	"index",
	"MERGE_HEAD",
	"CHERRY_PICK_HEAD",
	"REVERT_HEAD",
	"info/exclude",
	"carve/msg",
	"carve/op",
	"HEAD",
	"CARVE_MESSAGE",
	/* the Series pane without an upstream, and gc */
	"refs/remotes",
	"packed-refs",
	"reftable",
	"worktrees",
	/* a move without a rebase leaves it to the rebase where it runs */
	"hooks/post-rewrite",
	/* a reword without a rebase leaves them to git commit */
	"hooks/pre-commit",
	"hooks/prepare-commit-msg",
	"hooks/commit-msg",
	"hooks/post-commit",
	"COMMIT_EDITMSG",
	NULL,
};

static void gpath_add(struct repo *r, const char *name, char *abs)
{
	r->gpath_name = xrealloc(r->gpath_name,
				 (r->ngpath + 1) * sizeof(*r->gpath_name));
	r->gpath = xrealloc(r->gpath, (r->ngpath + 1) * sizeof(*r->gpath));
	r->gpath_name[r->ngpath] = xstrdup(name);
	r->gpath[r->ngpath++] = abs;
}

int repo_open(struct repo *r)
{
	struct strbuf out = STRBUF_INIT, cwd = STRBUF_INIT, e = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	const char *pos, *end, *l;
	size_t len, n = 3, k;
	char **lines;
	int i = 0;

	/*
	 * one git for the top, the prefix, our directory and the paths
	 * asked for later
	 */
	for (k = 0; known_paths[k]; k++)
		n++;
	lines = xcalloc(n, sizeof(*lines));
	argv_pushl(&a, "rev-parse", "--show-toplevel", "--show-prefix",
		   "--git-path", "carve", NULL);
	for (k = 0; known_paths[k]; k++)
		argv_pushl(&a, "--git-path", known_paths[k], NULL);
	if (run_git(&a, NULL, &out, &e)) {
		argv_clear(&a);
		sb_release(&out);
		free(lines);
		if (!strstr(sb_str(&e), "not a git repository")) {
			git_fail(r, "git rev-parse", &e);
			sb_release(&e);
			return -1;
		}
		sb_release(&e);
		return repo_err(r, NOT_A_WORK_TREE_MSG);
	}
	sb_release(&e);
	argv_clear(&a);
	pos = sb_str(&out);
	end = sb_str(&out) + out.len;
	while ((size_t)i < n && (l = next_line(&pos, end, &len)))
		lines[i++] = xstrndup(l, len);
	sb_release(&out);
	if (i < 3 || !*lines[0]) {
		for (k = 0; k < n; k++)
			free(lines[k]);
		free(lines);
		return repo_err(r, NOT_A_WORK_TREE_MSG);
	}
	/* --git-path is relative to the cwd (top + prefix): made absolute */
	sb_addf(&cwd, "%s/%s", lines[0], lines[1]);
	for (k = 2; k < (size_t)i; k++) {
		if (lines[k][0] != '/') {
			struct strbuf p = STRBUF_INIT;

			sb_addf(&p, "%s%s", cwd.buf, lines[k]);
			free(lines[k]);
			lines[k] = sb_detach(&p);
		}
		if (k >= 3)
			gpath_add(r, known_paths[k - 3], lines[k]);
	}
	sb_release(&cwd);
	if (chdir(lines[0])) {
		repo_err(r, "cannot chdir to %s: %s", lines[0],
			 strerror(errno));
		for (k = 0; k < 3; k++)
			free(lines[k]);
		free(lines);
		return -1;
	}
	r->top = lines[0];
	r->prefix = lines[1];
	r->carve_dir = lines[2];
	free(lines);
	return 0;
}

void repo_release(struct repo *r)
{
	size_t i;

	repo_prefetch_drop(r);
	for (i = 0; i < r->nrelease; i++)
		r->release[i](r);
	r->nrelease = 0;
	free(r->top);
	free(r->prefix);
	free(r->carve_dir);
	free(r->empty_tree);
	free(r->expect_head);
	r->expect_head = NULL;
	sb_release(&r->undo_what);
	sb_release(&r->last_patch);
	free(r->last_patch_from);
	r->last_patch_from = NULL;
	repo_txn_forget(r);
	repo_txn_unkeep(r);
	free(r->ie_stamp);
	free(r->ie_path);
	r->ie_stamp = r->ie_path = NULL;
	sb_release(&r->ie_line);
	free(r->ix_tree);
	free(r->ix_tree_stamp);
	argv_clear(&r->status_paths);
	for (i = 0; i < r->ngpath; i++) {
		free(r->gpath_name[i]);
		free(r->gpath[i]);
	}
	free(r->gpath_name);
	free(r->gpath);
	r->gpath_name = r->gpath = NULL;
	r->ngpath = 0;
	sb_release(&r->err);
	sb_release(&r->err_detail);
	sb_release(&r->warn);
	r->top = r->prefix = r->carve_dir = r->empty_tree = NULL;
}

char *carve_path(struct repo *r, const char *name)
{
	struct strbuf p = STRBUF_INIT;

	sb_addf(&p, "%s/%s", r->carve_dir, name);
	return sb_detach(&p);
}

struct prefetch {
	struct argv args;
	struct bg_proc bp;
};

void repo_prefetch(struct repo *r, const struct argv *args)
{
	struct prefetch *p;
	size_t i;

	r->pre = xrealloc(r->pre, (r->npre + 1) * sizeof(*r->pre));
	p = &r->pre[r->npre];
	memset(p, 0, sizeof(*p));
	p->bp.fd = -1;
	if (bg_start(&p->bp, args))
		return;
	for (i = 0; i < args->n; i++)
		argv_push(&p->args, args->v[i]);
	r->npre++;
}

static bool same_args(const struct argv *a, const struct argv *b)
{
	size_t i;

	if (a->n != b->n)
		return false;
	for (i = 0; i < a->n; i++)
		if (strcmp(a->v[i], b->v[i]))
			return false;
	return true;
}

/*
 * The exit status of the prefetched git args, with its output added to
 * out, or -1 when there is none. Its stderr is gone, so one that failed
 * counts as none when the error is wanted.
 */
static int take_prefetch(struct repo *r, const struct argv *args,
			 struct strbuf *out, bool want_err)
{
	struct prefetch p;
	size_t i;
	int rc;

	for (i = 0; i < r->npre && !same_args(&r->pre[i].args, args); i++)
		;
	if (i == r->npre)
		return -1;
	p = r->pre[i];
	r->pre[i] = r->pre[--r->npre];
	rc = bg_wait(&p.bp) == 1 ? p.bp.status : -1;
	if (rc > 0 && want_err)
		rc = -1;
	if (rc >= 0 && out)
		sb_add(out, p.bp.out.buf, p.bp.out.len);
	bg_stop(&p.bp);
	argv_clear(&p.args);
	return rc;
}

int git_argv(struct repo *r, const struct argv *args, struct strbuf *out,
	     struct strbuf *errb)
{
	int rc = r->npre ? take_prefetch(r, args, out, errb) : -1;

	return rc >= 0 ? rc : run_git(args, NULL, out, errb);
}

void repo_prefetch_drop(struct repo *r)
{
	while (r->npre) {
		struct prefetch *p = &r->pre[--r->npre];

		bg_stop(&p->bp);
		argv_clear(&p->args);
	}
	free(r->pre);
	r->pre = NULL;
}

const char *repo_git_path(struct repo *r, const char *name)
{
	struct strbuf abs = STRBUF_INIT;
	size_t i;
	char *p;

	for (i = 0; i < r->ngpath; i++)
		if (!strcmp(r->gpath_name[i], name))
			return r->gpath[i];
	p = git_line(r, "rev-parse", "--git-path", name, NULL);
	if (!p)
		return NULL;
	/* relative to the top, where repo_open went */
	if (p[0] != '/' && r->top)
		sb_addf(&abs, "%s/", r->top);
	sb_adds(&abs, p);
	free(p);
	gpath_add(r, name, sb_detach(&abs));
	return r->gpath[r->ngpath - 1];
}

/*
 * The index file's own checksum (its last 20 bytes, hex), or NULL when
 * there is none to trust (no index, index.skipHash). Nearly free, unlike
 * git write-tree on a large index.
 */
char *repo_index_path(struct repo *r)
{
	const char *env = getenv("GIT_INDEX_FILE");
	struct strbuf path = STRBUF_INIT;
	char *slash;

	if (env && *env)
		return xstrdup(env);
	/* carve_dir is $GIT_DIR/carve of this worktree */
	sb_adds(&path, r->carve_dir);
	slash = strrchr(path.buf, '/');
	if (!slash) {
		sb_release(&path);
		return NULL;
	}
	path.len = (size_t)(slash - path.buf);
	path.buf[path.len] = '\0';
	sb_adds(&path, "/index");
	return sb_detach(&path);
}

void repo_txn_forget(struct repo *r)
{
	free(r->txn_expect);
	free(r->undo_tree);
	free(r->undo_stamp);
	free(r->txn_before);
	free(r->txn_after);
	free(r->txn_after_stamp);
	r->txn_expect = r->txn_before = r->undo_tree = r->undo_stamp = NULL;
	r->txn_after = r->txn_after_stamp = NULL;
	r->txn_done = false;
	while (r->txn_nfiles) {
		struct txn_file *f = &r->txn_files[--r->txn_nfiles];

		free(f->path);
		sb_release(&f->was);
		sb_release(&f->made);
	}
	free(r->txn_files);
	r->txn_files = NULL;
	free(r->op_head);
	free(r->op_index);
	free(r->op_stamp);
	free(r->op_before);
	r->op_head = r->op_index = r->op_stamp = r->op_before = NULL;
	r->op_lost = false;
}

const struct strbuf *repo_index_bound(const struct repo *r)
{
	return r->txn_keep	  ? &r->txn_made :
	       r->index_bound_set ? &r->index_bound :
				    NULL;
}

void repo_txn_unkeep(struct repo *r)
{
	sb_release(&r->txn_was);
	sb_release(&r->txn_made);
	r->txn_keep = r->txn_had_index = false;
	sb_release(&r->index_bound);
	r->index_bound_set = false;
}

/* The stamp of an index of size bytes that ends in tail. */
static char *stamp_from(const unsigned char *tail, long size)
{
	struct strbuf sb = STRBUF_INIT;
	bool zero = true;
	size_t i;

	for (i = 0; i < 20; i++) {
		zero &= !tail[i];
		sb_addf(&sb, "%02x", tail[i]);
	}
	sb_addf(&sb, "-%ld", size);
	if (zero) {
		sb_release(&sb);
		return NULL;
	}
	return sb_detach(&sb);
}

char *index_stamp_of(const char *data, size_t len)
{
	if (len <= 40)
		return NULL;
	return stamp_from((const unsigned char *)data + len - 20, (long)len);
}

char *repo_index_stamp(struct repo *r)
{
	char *path = repo_index_path(r), *res = NULL;
	unsigned char tail[20];
	struct stat s;
	FILE *f;

	f = path ? fopen(path, "rb") : NULL;
	if (!f)
		goto out;
	if (!fstat(fileno(f), &s) && s.st_size > 40 &&
	    !fseek(f, -20L, SEEK_END) && fread(tail, 1, 20, f) == 20)
		res = stamp_from(tail, (long)s.st_size);
	fclose(f);
out:
	free(path);
	return res;
}

char *repo_head_branch(struct repo *r, bool *known)
{
	const char *path = repo_git_path(r, "HEAD");
	char buf[512], *res = NULL, *nl;
	size_t n;
	FILE *f;

	*known = false;
	if (!path || !(f = fopen(path, "r")))
		return NULL;
	n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n < sizeof(buf) ? n : sizeof(buf) - 1] = '\0';
	if ((nl = strchr(buf, '\n')))
		*nl = '\0';
	if (!strncmp(buf, "ref: refs/heads/", 16)) {
		/* a reftable repository's HEAD names no real branch */
		if (strcmp(buf + 16, ".invalid")) {
			res = xstrdup(buf + 16);
			*known = true;
		}
	} else if (n >= 40 && strspn(buf, "0123456789abcdef") == strlen(buf)) {
		*known = true; /* detached */
	}
	return res;
}

char *repo_git_path_dup(struct repo *r, const char *name)
{
	const char *p = repo_git_path(r, name);

	return p ? xstrdup(p) : NULL;
}

bool repo_has_refs(struct repo *r, const char *dir_name)
{
	struct strbuf data = STRBUF_INIT, pat = STRBUF_INIT;
	const char *dir = repo_git_path(r, dir_name);
	const char *packed;
	bool any = false;
	DIR *d;

	packed = repo_git_path(r, "packed-refs");

	/* the reftable backend keeps no files, ask git */
	if (git_path_exists(r, "reftable")) {
		char *one;

		sb_addf(&pat, "%s/", dir_name);
		one = git_line(r, "for-each-ref", "--count=1",
			       "--format=%(refname)", pat.buf, NULL);
		any = one && *one;
		free(one);
		sb_reset(&r->err);
		sb_release(&pat);
		return any;
	}
	if (dir && (d = opendir(dir))) {
		struct dirent *e;

		while (!any && (e = readdir(d)))
			any = e->d_name[0] != '.';
		closedir(d);
	}
	sb_addf(&pat, " %s/", dir_name);
	if (!any && packed && !read_file(packed, &data))
		any = strstr(sb_str(&data), pat.buf) != NULL;
	sb_release(&data);
	sb_release(&pat);
	return any;
}

bool git_path_exists(struct repo *r, const char *name)
{
	const char *p = repo_git_path(r, name);
	struct stat s;

	return p && stat(p, &s) == 0;
}
