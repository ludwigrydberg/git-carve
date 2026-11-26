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

int worktree_discard(struct repo *r, const char *path, const char *sel,
		     const char *expect)
{
	struct split_take t;

	if (split_take_begin(r, path, &t))
		return -1;
	if (sel ? discard_lines(r, path, sel, expect) : discard_file(r, path)) {
		split_take_release(&t);
		return -1;
	}
	return split_take_end(r, &t);
}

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

/* Lines of a file, discarded only when it is still what was checked. */
static int discard_one(struct repo *r, const struct line_sel *s,
		       const struct saved_file *was, struct saved_file *wrote)
{
	test_point("discard:write");
	const char *sel = s->sel && *s->sel ? s->sel : NULL;
	struct split_take t;

	if (!is_saved(s->path, was))
		return repo_err(r, "%s was changed meanwhile: nothing done",
				s->path);
	if (split_take_begin(r, s->path, &t))
		return -1;
	if (sel ? discard_lines(r, s->path, sel, NULL) :
		  discard_file(r, s->path)) {
		split_take_release(&t);
		return -1;
	}
	/* one read of what was written, for the put back and the target */
	if (save_file(r, s->path, wrote)) {
		split_take_release(&t);
		return -1;
	}
	return split_take_end_as(r, &t, wrote->data.buf, wrote->data.len,
				 wrote->exists);
}

int worktree_discard_batch(struct repo *r, const struct line_sel *v, size_t n)
{
	struct saved_file *saved = NULL, *wrote = NULL;
	struct strbuf target = STRBUF_INIT;
	struct txn t = TXN_INIT;
	size_t i, done = 0;
	bool had_target;
	int rc = 0;

	/*
	 * The index side (a new file's intent-to-add entry) in a
	 * transaction, which a failure throws away
	 */
	if (txn_begin(r, &t)) {
		r->untouched = true;
		return -1;
	}
	/* every diff is checked before a line goes */
	for (i = 0; i < n && !rc; i++) {
		struct fdiff *fd = NULL;

		if (!v[i].expect)
			continue;
		if (load_diff(r, v[i].path, false, &fd) ||
		    !diff_has_id(r, v[i].path, fd, v[i].expect))
			rc = -1;
		if (fd)
			fdiff_free(fd);
		free(fd);
	}
	/*
	 * and every file saved as it was checked, and the target of a split
	 * in progress, which a discard changes too: all put back when a later
	 * file cannot be written
	 */
	had_target = !rc && !state_read(r, "target", &target);
	saved = xcalloc(n, sizeof(*saved));
	wrote = xcalloc(n, sizeof(*wrote));
	for (i = 0; i < n; i++)
		saved[i].data = wrote[i].data = (struct strbuf)STRBUF_INIT;
	for (i = 0; i < n && !rc; i++)
		rc = save_file(r, v[i].path, &saved[i]);
	/* done counts the files written, to put back */
	for (i = 0; i < n && !rc; i++) {
		rc = discard_one(r, &v[i], &saved[i], &wrote[i]);
		if (!rc)
			done++;
	}
	if (!rc)
		rc = txn_commit(r, &t);
	else
		txn_abort(r, &t);
	if (rc && done) {
		for (i = 0; i < done; i++)
			put_back(r, v[i].path, &saved[i], &wrote[i]);
		put_back_target(r, had_target, &target);
	}
	if (rc)
		r->untouched = true;
	saved_free(saved, n);
	saved_free(wrote, n);
	sb_release(&target);
	return rc;
}
