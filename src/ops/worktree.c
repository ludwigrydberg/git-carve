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

/* A work-tree file as it was, to put back. */
struct saved_file {
	struct strbuf data;
	bool exists;
	mode_t mode;
};

static int save_file(struct repo *r, const char *path, struct saved_file *f)
{
	struct stat st;

	f->exists = !lstat(path, &st);
	if (!f->exists)
		return errno == ENOENT ? 0 :
					 repo_err(r, "cannot read %s", path);
	if (!S_ISREG(st.st_mode))
		return repo_err(r, "%s is no file to throw lines out of", path);
	f->mode = st.st_mode & 07777;
	return read_file(path, &f->data) ? repo_err(r, "cannot read %s", path) :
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
	same = f->exists && S_ISREG(st.st_mode) &&
	       (st.st_mode & 07777) == f->mode && !read_file(path, &now) &&
	       now.len == f->data.len &&
	       !memcmp(sb_str(&now), sb_str(&f->data), now.len);
	sb_release(&now);
	return same;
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
	if (!was->exists) {
		unlink(path);
		return;
	}
	if (!write_file(path, was->data.buf, was->data.len))
		chmod(path, was->mode);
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
 * Lines of a file, discarded only when it is still what was checked.
 * *written says that git wrote the file, also when a later step failed,
 * so that the caller puts it back.
 */
static int discard_one(struct repo *r, const struct line_sel *s,
		       const struct saved_file *was, struct saved_file *wrote,
		       bool *written)
{
	const char *sel = s->sel && *s->sel ? s->sel : NULL;
	struct split_take t;

	*written = false;
	test_point("discard:write");
	if (!is_saved(s->path, was))
		return repo_err(r, "%s was changed meanwhile: nothing done",
				s->path);
	if (split_take_begin(r, s->path, &t))
		return -1;
	if (sel ? discard_lines(r, s->path, sel, NULL) :
		  discard_file(r, s->path)) {
		split_take_release(&t);
		/* git apply and checkout write all of it or nothing */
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

/* The files of v as found (saved) and written, left in r for undo. */
static void own_files(struct repo *r, const struct line_sel *v, size_t n,
		      struct saved_file *saved, struct saved_file *wrote)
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
		saved[i].data = wrote[i].data = (struct strbuf)STRBUF_INIT;
	}
	r->txn_nfiles = n;
}

int worktree_discard_batch(struct repo *r, const struct line_sel *v, size_t n)
{
	struct saved_file *saved = NULL, *wrote = NULL;
	struct strbuf target = STRBUF_INIT;
	bool had_target, *written;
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
		own_files(r, v, n, saved, wrote);
	saved_free(saved, n);
	saved_free(wrote, n);
	free(written);
	sb_release(&target);
	return rc;
}
