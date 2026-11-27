// SPDX-License-Identifier: MIT
/* Changes of the work tree that a split in progress must know of. */
#include "base/carvelock.h"
#include "ops/worktree.h"
#include "base/testpoint.h"
#include "change/txn.h"
#include "change/patch.h"
#include "ops/split.h"
#include "ops/undo.h"
#include "change/conflict.h"
#include "change/subst.h"
#include "read/diffload.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "shared/opstate.h"
#include "base/catfile.h"

int worktree_remove(struct repo *r, const char *path)
{
	if (!repo_rev_status(r, SPLIT_REF))
		return repo_err(r, SPLIT_BUSY_MOVE_MSG);
	return remove_file(r, path);
}

int worktree_resolve(struct repo *r, const char *path, int n, bool theirs)
{
	struct undo_state ub;
	int rc;

	if (carve_lock(r, "resolve"))
		return -1;
	if (undo_conflict_begin(r, &ub, path)) {
		carve_unlock(r);
		return -1;
	}
	rc = resolve_conflict(r, path, n, theirs);
	undo_conflict_end(r, &ub, path);
	carve_unlock(r);
	return rc;
}

int worktree_substitute(struct repo *r, const char *path, const char *sel,
			const char *expr, const char *expect)
{
	struct strbuf err = STRBUF_INIT;
	struct line_range *rg = NULL;
	struct fdiff *fd = NULL;
	int changed = -1;
	struct subst s;
	size_t n = 0;

	if (expect) {
		/* the lines are those of the diff that was shown */
		bool same = !load_diff(r, path, false, &fd) &&
			    diff_has_id(r, path, fd, expect);

		if (fd)
			fdiff_free(fd);
		free(fd);
		if (!same)
			return -1;
	}
	if (subst_parse(expr, &s, &err)) {
		repo_err(r, "%s", err.buf);
		sb_release(&err);
		return -1;
	}
	if (sel && subst_ranges(sel, &rg, &n, &err))
		repo_err(r, "%s", err.buf);
	else
		changed = subst_file(r, path, rg, n, &s);
	if (!changed)
		changed = repo_err(r, "no match in %s",
				   sel ? "those lines" : "the file");
	subst_free(&s);
	free(rg);
	sb_release(&err);
	return changed;
}

/* The refusal when a file changed after it was saved. */
#define FILE_CHANGED_MSG "%s was changed meanwhile: nothing done"

/*
 * A work-tree file as it was, to put back: a regular file's bytes or a
 * symlink's target, and its st_mode with the type.
 */
struct saved_file {
	struct strbuf data;
	bool exists;
	mode_t mode;
	/* when it last changed: any write since, even of these bytes, shows */
	long long ctime_s, ctime_ns, ino;
};

/* The inode change time of st, in nanoseconds where the system has them. */
static void change_time(const struct stat *st, long long *s, long long *ns)
{
	*s = (long long)st->st_ctime;
#ifdef __APPLE__
	*ns = (long long)st->st_ctimespec.tv_nsec;
#else
	*ns = (long long)st->st_ctim.tv_nsec;
#endif
}

/* The bytes of a regular file or the target of a symlink at path. */
static int read_image(const char *path, const struct stat *st,
		      struct strbuf *out)
{
	if (S_ISLNK(st->st_mode)) {
		char buf[4096];
		ssize_t n = readlink(path, buf, sizeof(buf));

		if (n < 0)
			return -1;
		sb_add(out, buf, (size_t)n);
		return 0;
	}
	return S_ISREG(st->st_mode) ? read_file(path, out) : -1;
}

static int save_file(struct repo *r, const char *path, struct saved_file *f)
{
	struct stat st;

	f->exists = !lstat(path, &st);
	if (!f->exists)
		return errno == ENOENT ? 0 :
					 repo_err(r, "cannot read %s", path);
	if (!S_ISREG(st.st_mode) && !S_ISLNK(st.st_mode))
		return repo_err(r, "%s is no file to throw lines out of", path);
	f->mode = st.st_mode;
	f->ino = (long long)st.st_ino;
	change_time(&st, &f->ctime_s, &f->ctime_ns);
	return read_image(path, &st, &f->data) ?
		       repo_err(r, "cannot read %s", path) :
		       0;
}

/* Whether path is as f has it: there or not, the same bytes. */
static bool is_saved(const char *path, const struct saved_file *f)
{
	struct strbuf now = STRBUF_INIT;
	struct stat st;
	bool same;

	if (lstat(path, &st))
		return !f->exists && errno == ENOENT;
	/* the type and, for a regular file, the permissions too */
	same = f->exists &&
	       (S_ISLNK(st.st_mode) ? S_ISLNK(f->mode) :
				      st.st_mode == f->mode) &&
	       !read_image(path, &st, &now) && now.len == f->data.len &&
	       !memcmp(sb_str(&now), sb_str(&f->data), now.len);
	sb_release(&now);
	return same;
}

/* Write the saved image was at path (or remove path, when there was none). */
static void write_saved(struct repo *r, const char *path,
			const struct saved_file *was)
{
	unlink(path);
	if (!was->exists)
		return;
	if (S_ISLNK(was->mode)) {
		if (symlink(sb_str(&was->data), path))
			repo_warn(r, "warning: cannot put back %s\n", path);
		return;
	}
	if (!write_file(path, was->data.buf, was->data.len))
		chmod(path, was->mode & 07777);
}

/*
 * Whether path is what a git checkout of it left: gone, or the index's
 * version (hash-object applies the same filters).
 */
static bool checkout_left(struct repo *r, const char *path)
{
	struct strbuf entry = STRBUF_INIT, now = STRBUF_INIT;
	bool left = false;
	const char *sha;
	struct stat st;

	if (lstat(path, &st))
		return errno == ENOENT;
	/* the entry is "<mode> <sha> <stage>\t<path>" */
	if (index_entry_of(r, path, &entry) > 0 &&
	    !git_out(r, &now, "hash-object", "--", path, NULL)) {
		sb_rtrim(&now);
		sha = strchr(sb_str(&entry), ' ');
		left = sha && now.len && !strncmp(sha + 1, now.buf, now.len) &&
		       sha[1 + now.len] == ' ';
	}
	sb_release(&entry);
	sb_release(&now);
	return left;
}

/*
 * Put the file back as it was, when it still has what the discard wrote:
 * a save of another program since stays.
 */
static void put_back(struct repo *r, const char *path,
		     const struct saved_file *was,
		     const struct saved_file *wrote)
{
	if (!is_saved(path, wrote)) {
		repo_warn(r,
			  "warning: %s changed since it was written, and "
			  "it stays as it is now\n",
			  path);
		return;
	}
	write_saved(r, path, was);
}

/* The target of a split as it was: had or not, with its text target. */
static void put_back_target(struct repo *r, bool had,
			    const struct strbuf *target)
{
	char *path;

	if (had) {
		state_write(r, "target", target->buf, target->len);
		return;
	}
	path = carve_path(r, "target");
	if (path)
		unlink(path);
	free(path);
}

/* Free n saved files of v. */
static void saved_free(struct saved_file *v, size_t n)
{
	size_t i;

	for (i = 0; v && i < n; i++)
		sb_release(&v[i].data);
	free(v);
}

/*
 * Whether path is still the very file saved as f: the same bytes, and not
 * written since, so that a write of other bytes in between and back again
 * shows too.
 */
static bool still_saved(const char *path, const struct saved_file *f)
{
	long long s, ns;
	struct stat st;

	if (!is_saved(path, f))
		return false;
	if (!f->exists)
		return true;
	if (lstat(path, &st))
		return false;
	change_time(&st, &s, &ns);
	return s == f->ctime_s && ns == f->ctime_ns &&
	       (long long)st.st_ino == f->ino;
}

/* Remove dir and what checkout-index made in it on the way to path. */
static void remove_prepared(const char *dir, const char *path)
{
	struct strbuf p = STRBUF_INIT;
	char *slash;

	sb_addf(&p, "%s/%s", dir, path);
	unlink(p.buf);
	while ((slash = strrchr(p.buf, '/')) && slash > p.buf + strlen(dir)) {
		*slash = '\0';
		rmdir(p.buf);
	}
	rmdir(dir);
	sb_release(&p);
}

/*
 * Make the missing directories above path, those made listed in made to
 * remove again when the file cannot be put there.
 */
static int make_dirs(const char *path, struct argv *made)
{
	char *p = xstrdup(path), *s;
	int rc = 0;

	for (s = strchr(p, '/'); s && !rc; s = strchr(s + 1, '/')) {
		struct stat st;

		*s = '\0';
		if (lstat(p, &st)) {
			if (mkdir(p, 0777))
				rc = -1;
			else
				argv_push(made, p);
		} else if (!S_ISDIR(st.st_mode)) {
			rc = -1;
		}
		*s = '/';
	}
	free(p);
	return rc;
}

/*
 * The index's version of path, which git checks out as git checkout does
 * (its permissions, core.symlinks, filters) into a directory of its own
 * in the state directory, put in place of path by a rename only after a
 * last check that path is still was: what is owned is then exactly what
 * was written (wrote), with no read of path after it, and a checkout
 * that fails (a symlink this system cannot make) touches nothing. 1, with
 * nothing done, when the state directory is on another file system than
 * the work tree.
 */
static int checkout_prepared(struct repo *r, const char *path,
			     const struct saved_file *was,
			     struct saved_file *wrote, bool *written)
{
	struct strbuf prefix = STRBUF_INIT, file = STRBUF_INIT,
		      tmpl = STRBUF_INIT;
	struct argv dirs = ARGV_INIT;
	char *made_dir = NULL, *dir;
	struct stat top, state;
	int rc = -1;
	size_t i;

	/*
	 * in the state directory, out of the way of git add, when it is on
	 * the work tree's file system for the rename: else (1) git checkout
	 * writes the file in place, as before
	 */
	if (test_flag("other-fs") ||
	    (mkdir(r->carve_dir, 0777) && errno != EEXIST) || stat(".", &top) ||
	    stat(r->carve_dir, &state) || top.st_dev != state.st_dev)
		return 1;
	sb_addf(&tmpl, "%s/checkout-%ld-XXXXXX", r->carve_dir, (long)getpid());
	dir = tmpl.buf;
	made_dir = mkdtemp(dir);
	if (!made_dir) {
		repo_err(r, "cannot make a directory to check %s out", path);
		goto out;
	}
	sb_addf(&prefix, "--prefix=%s/", dir);
	sb_addf(&file, "%s/%s", dir, path);
	if (git_out(r, NULL, "checkout-index", prefix.buf, "--", path, NULL) ||
	    save_file(r, file.buf, wrote)) {
		repo_err(r, "cannot check out %s", path);
		goto out;
	}
	test_point("discard:put");
	if (!still_saved(path, was)) {
		repo_err(r, FILE_CHANGED_MSG, path);
		goto out;
	}
	if (make_dirs(path, &dirs) || rename(file.buf, path)) {
		repo_err(r, "cannot put %s in place: %s", path,
			 strerror(errno));
		for (i = dirs.n; i > 0; i--)
			rmdir(dirs.v[i - 1]);
		goto out;
	}
	*written = true;
	rc = 0;
out:
	if (made_dir)
		remove_prepared(dir, path);
	argv_clear(&dirs);
	sb_release(&prefix);
	sb_release(&file);
	sb_release(&tmpl);
	return rc;
}

/*
 * Lines of a file, discarded only when it is still what was checked.
 * *written says that the file was written, also when a later step
 * failed, so that the caller puts it back.
 */
static int discard_one(struct repo *r, const struct line_sel *s,
		       const struct saved_file *was, struct saved_file *wrote,
		       bool *written)
{
	const char *sel = s->sel && *s->sel ? s->sel : NULL;
	struct split_take t;
	int kind = sel ? -2 : discard_file_kind(r, s->path), rc;

	*written = false;
	if (kind == -1)
		return -1;
	test_point("discard:write");
	if (!still_saved(s->path, was))
		return repo_err(r, FILE_CHANGED_MSG, s->path);
	if (split_take_begin(r, s->path, &t))
		return -1;
	test_point("discard:apply");
	if (kind == DISCARD_CHECKOUT) {
		/* the bytes written are known without reading the file */
		rc = checkout_prepared(r, s->path, was, wrote, written);
		if (rc < 0) {
			split_take_release(&t);
			return -1;
		}
		if (!rc)
			return split_take_end_as(r, &t, wrote->data.buf,
						 wrote->data.len,
						 wrote->exists);
	}
	if (sel ? discard_lines(r, s->path, sel, NULL) :
		  discard_file(r, s->path)) {
		split_take_release(&t);
		/*
		 * git checkout in place that failed after it removed or
		 * wrote the file (a symlink it cannot make, a failing hook):
		 * the saved image goes back, but only over what that checkout
		 * left, never over a save of another program
		 */
		if (kind == DISCARD_CHECKOUT && !is_saved(s->path, was) &&
		    checkout_left(r, s->path))
			write_saved(r, s->path, was);
		return -1;
	}
	*written = true;
	/* one read of what was written, for the put back and the target */
	if (save_file(r, s->path, wrote)) {
		split_take_release(&t);
		return -1;
	}
	return split_take_end_as(r, &t, wrote->data.buf, wrote->data.len,
				 wrote->exists);
}

/*
 * The files of v as found (saved) and written, left in r for undo, with
 * which were intent-to-add in the index the transaction began from.
 */
static void own_files(struct repo *r, const struct line_sel *v, size_t n,
		      struct saved_file *saved, struct saved_file *wrote,
		      const bool *ita)
{
	size_t i;

	r->txn_files = xcalloc(n + 1, sizeof(*r->txn_files));
	for (i = 0; i < n; i++) {
		struct txn_file *f = &r->txn_files[i];

		f->path = xstrdup(v[i].path);
		f->was = saved[i].data;
		f->made = wrote[i].data;
		f->was_mode = saved[i].exists ? (unsigned)saved[i].mode : 0;
		f->made_mode = wrote[i].exists ? (unsigned)wrote[i].mode : 0;
		f->ita = ita[i];
		saved[i].data = wrote[i].data = (struct strbuf)STRBUF_INIT;
	}
	r->txn_nfiles = n;
}

int worktree_discard_batch(struct repo *r, const struct line_sel *v, size_t n)
{
	struct saved_file *saved = NULL, *wrote = NULL;
	bool had_target, *written, *ita = NULL;
	struct strbuf target = STRBUF_INIT;
	struct txn t = TXN_INIT;
	int rc = 0;
	size_t i;

	/*
	 * The index side (a new file's intent-to-add entry) in a
	 * transaction, which a failure throws away
	 */
	if (txn_begin(r, &t)) {
		r->untouched = true;
		return -1;
	}
	/*
	 * every file saved first, and the target of a split in progress,
	 * which a discard changes too: what is checked below and written
	 * is this image, and all goes back when a later file fails
	 */
	had_target = !state_read(r, "target", &target);
	saved = xcalloc(n, sizeof(*saved));
	wrote = xcalloc(n, sizeof(*wrote));
	written = xcalloc(n, sizeof(*written));
	for (i = 0; i < n; i++)
		saved[i].data = wrote[i].data = (struct strbuf)STRBUF_INIT;
	for (i = 0; i < n && !rc; i++)
		rc = save_file(r, v[i].path, &saved[i]);
	/* intent-to-add in the copy, for undo: the start of everything */
	ita = xcalloc(n + 1, sizeof(*ita));
	if (!rc && r->txn_expect) {
		const char **paths = xcalloc(n + 1, sizeof(*paths));

		for (i = 0; i < n; i++)
			paths[i] = v[i].path;
		rc = undo_ita_paths(r, paths, n, ita);
		free(paths);
	}
	/* every diff is checked before a line goes */
	for (i = 0; i < n && !rc; i++) {
		struct fdiff *fd = NULL;

		test_point("discard:check");
		if (!v[i].expect)
			continue;
		if (load_diff(r, v[i].path, false, &fd) ||
		    !diff_has_id(r, v[i].path, fd, v[i].expect))
			rc = -1;
		if (fd)
			fdiff_free(fd);
		free(fd);
	}
	for (i = 0; i < n && !rc; i++)
		rc = discard_one(r, &v[i], &saved[i], &wrote[i], &written[i]);
	if (!rc)
		rc = txn_commit(r, &t);
	else
		txn_abort(r, &t);
	if (rc) {
		for (i = 0; i < n; i++)
			if (written[i])
				put_back(r, v[i].path, &saved[i], &wrote[i]);
		put_back_target(r, had_target, &target);
	}
	if (rc)
		r->untouched = true;
	else if (r->txn_expect)
		/* the undo entry holds these, not the files as they are later */
		own_files(r, v, n, saved, wrote, ita);
	saved_free(saved, n);
	saved_free(wrote, n);
	free(written);
	free(ita);
	sb_release(&target);
	return rc;
}
