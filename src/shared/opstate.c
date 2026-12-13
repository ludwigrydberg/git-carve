// SPDX-License-Identifier: MIT
/*
 * The state of an operation in progress, as files in $GIT_DIR/carve, the
 * per-worktree refs, and the work tree saved while a rebase runs.
 */
#include "change/txn.h"
#include "base/gitver.h"
#include "base/indexfile.h"
#include "base/testpoint.h"
#include "shared/opstate.h"
#include "read/status.h"
#include "base/catfile.h"
#include "base/spawn.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * The work-tree snapshot (WT_REF) when it is this operation's own (saved
 * by its save_worktree), else NULL: one an earlier operation left to put
 * back is no one's to restore.
 */
static char *worktree_snapshot(struct repo *r)
{
	struct strbuf mine = STRBUF_INIT;
	char *s = repo_rev(r, WT_REF);

	if (s && (state_read(r, "snapshot", &mine) ||
		  (sb_rtrim(&mine), strcmp(sb_str(&mine), s)))) {
		free(s);
		s = NULL;
	}
	sb_release(&mine);
	return s;
}

bool worktree_saved(struct repo *r)
{
	char *s = worktree_snapshot(r);

	free(s);
	return s != NULL;
}

/*
 * git stash create refused, which it does for a file marked intent-to-add
 * (git add -N). Run it again on a copy of the index with those files added
 * whole, so the snapshot has them, and keep their paths in the state
 * ("ita") to mark them again when it is put back. The index stays as it
 * is. Returns 0 with the snapshot in out, -1 when there are none or on
 * errors.
 */
static int save_with_ita(struct repo *r, struct strbuf *out)
{
	struct strbuf ita = STRBUF_INIT, o = STRBUF_INIT;
	struct txn t = TXN_INIT;
	int rc = -1;

	if (index_ita(r, NULL, 0, &ita) || !ita.len || txn_begin(r, &t))
		goto out;
	if (!git_in(r, ita.buf, ita.len, &o, "--literal-pathspecs", "add",
		    "--pathspec-from-file=-", "--pathspec-file-nul", NULL) &&
	    !git_out(r, out, "stash", "create", "git carve", NULL))
		rc = 0;
	txn_abort(r, &t);
	if (!rc && out->len && state_write(r, "ita", ita.buf, ita.len))
		rc = -1;
out:
	sb_release(&ita);
	sb_release(&o);
	return rc;
}

/*
 * The files saved_with_ita added whole marked intent-to-add again, in the
 * index as restore left it: out of it first, as git add -N leaves an entry
 * that is there as it is.
 */
static int mark_ita_again(struct repo *r)
{
	struct strbuf ita = STRBUF_INIT, o = STRBUF_INIT;
	int rc = 0;

	if (state_read(r, "ita", &ita) || !ita.len)
		goto out;
	if (git_in(r, ita.buf, ita.len, &o, "--literal-pathspecs", "rm", "-q",
		   "--cached", "--ignore-unmatch", "--pathspec-from-file=-",
		   "--pathspec-file-nul", NULL) ||
	    git_in(r, ita.buf, ita.len, &o, "--literal-pathspecs", "add", "-N",
		   "--pathspec-from-file=-", "--pathspec-file-nul", NULL))
		rc = -1;
out:
	sb_release(&ita);
	sb_release(&o);
	return rc;
}

/*
 * git stash create into out. git 2.50 fails once on files that were only
 * touched, until the index is refreshed: then it runs again.
 */
static int stash_create(struct repo *r, struct strbuf *out)
{
	if (!git_out(r, out, "stash", "create", "git carve", NULL))
		return 0;
	sb_reset(out);
	if (git_quiet(r, "update-index", "-q", "--refresh", NULL))
		sb_reset(&r->err);
	return git_out(r, out, "stash", "create", "git carve", NULL);
}

/*
 * Snapshot the index and work tree with git stash create, which makes a
 * commit whose tree is the work tree and whose second parent is the index,
 * and keep it in a ref, as this operation's (state "snapshot"). The caller
 * then cleans the work tree for the rebase. A snapshot that is not this
 * operation's (one an earlier operation left to put back) is never
 * replaced or dropped: with changes to save, that is refused.
 */
int save_worktree(struct repo *r)
{
	char *pending = repo_rev(r, WT_REF);
	struct strbuf out = STRBUF_INIT;
	int rc = 0;

	if (stash_create(r, &out) && (sb_reset(&out), save_with_ita(r, &out))) {
		free(pending);
		sb_release(&out);
		return repo_err(r, "cannot save the work tree state (git "
				   "stash create failed)");
	}
	sb_rtrim(&out);
	/*
	 * nothing changed (a squash on a clean tree): nothing to put back,
	 * and a snapshot left from before stays as it is (it is no one's of
	 * this operation, so nothing restores it)
	 */
	if (!out.len) {
		free(pending);
		sb_release(&out);
		return 1;
	}
	if (pending) {
		repo_err(r,
			 "your files from an earlier operation are still saved "
			 "in " WT_REF " (%.7s): git stash apply " WT_REF
			 " puts them back, then git update-ref -d " WT_REF
			 " drops it; nothing done",
			 pending);
		free(pending);
		sb_release(&out);
		return -1;
	}
	if (git_quiet(r, "update-ref", WT_REF, out.buf, "", NULL) ||
	    state_write(r, "snapshot", out.buf, out.len))
		rc = -1;
	sb_release(&out);
	return rc;
}

/*
 * Put the work tree files back exactly as they were, and the index to
 * HEAD, or with staged to the index as it was. Nothing is merged, and the
 * rebase never rewrites the user's files.
 */
/*
 * The work tree files of snapshot s back, those where s differs from HEAD.
 * The work tree is HEAD's here (the operation is done or rolled back), so
 * the rest are as s has them already, and the whole tree is not checked
 * out again. Two gits, the first reads no index.
 */
static int restore_snapshot_files(struct repo *r, const char *s)
{
	struct strbuf paths = STRBUF_INIT, e = STRBUF_INIT;
	struct run_opts o = { 0 };
	struct argv a = ARGV_INIT;
	int rc = -1;

	if (git_out(r, &paths, "diff-tree", "-r", "--name-only", "-z",
		    "--no-renames", "HEAD", s, NULL))
		goto out;
	rc = 0;
	if (!paths.len)
		goto out;
	o.in = paths.buf;
	o.inlen = paths.len;
	argv_pushl(&a, "--literal-pathspecs", "restore", "--source", s,
		   "--worktree", "--pathspec-from-file=-",
		   "--pathspec-file-nul", NULL);
	if (run_git(&a, &o, NULL, &e))
		rc = git_fail(r, "git restore", &e);
out:
	argv_clear(&a);
	sb_release(&paths);
	sb_release(&e);
	return rc;
}

/*
 * restore_worktree_checked, and with restage (not NULL) that patch
 * applied to the index too, in the same transaction, so that the snapshot
 * goes only when both are done. *unfit says it did not apply.
 */
static int restore(struct repo *r, bool staged, bool check, char **first,
		   const struct strbuf *restage, bool *unfit)
{
	struct strbuf idx = STRBUF_INIT, out = STRBUF_INIT;
	/* only this operation's snapshot: an earlier one stays pending */
	char *s = worktree_snapshot(r);
	struct txn t = TXN_INIT;
	int rc = 0;

	if (first)
		*first = NULL;
	if (!s)
		return 0;
	/*
	 * the index copied once, and checked and put back on that copy: it
	 * becomes the index only when no other git wrote it since
	 */
	if (txn_begin(r, &t)) {
		free(s);
		return -1;
	}
	if (check) {
		/* a status that cannot be read is no proof that nothing changed */
		if (git_out(r, &out, "--no-optional-locks", "status",
			    "--porcelain", "-z", "--untracked-files=no", NULL))
			rc = 1,
			*first = xstrdup("(git status failed, so unknown)");
		else if (out.len > 3)
			rc = 1, *first = xstrdup(out.buf + 3);
		if (rc) {
			txn_abort(r, &t);
			goto out;
		}
	}
	if (restore_snapshot_files(r, s))
		rc = -1;
	sb_addf(&idx, "%s^2^{tree}", s);
	if (!rc && staged)
		rc = git_quiet(r, "read-tree", idx.buf, NULL) ? -1 : 0;
	else if (!rc)
		rc = git_quiet(r, "reset", "-q", NULL) ? -1 : 0;
	if (!rc && restage && restage->len) {
		struct run_opts o = { .in = restage->buf,
				      .inlen = restage->len };
		struct argv a = ARGV_INIT;

		/* an older git applies it only where it fits as it is */
		argv_pushl(&a, "apply", "--cached", NULL);
		if (git_can(r, GIT_APPLY_CACHED_3WAY))
			argv_push(&a, "--3way");
		argv_pushl(&a, "--whitespace=nowarn", "-", NULL);
		*unfit = run_git(&a, &o, NULL, NULL) != 0;
		argv_clear(&a);
	}
	/* last, as the snapshot's index and restage have those files whole */
	if (!rc && mark_ita_again(r))
		rc = -1;
	if (rc) {
		txn_abort(r, &t);
		/* abort puts it back while the operation is in progress */
		repo_warn(r,
			  "warning: your work tree state is saved in %s "
			  "(%.7s); %s",
			  WT_REF, s,
			  op_in_progress(r) ?
				  "{abort} puts it back" :
				  "restore it with git restore --source=" WT_REF
				  " --worktree -- .");
		goto out;
	}
	test_point("restore:publish");
	if (txn_commit(r, &t)) {
		/* the files are back, the index as the other git left it */
		sb_reset(&r->err);
		rc = 1;
		if (first)
			*first = xstrdup("the index");
		goto out;
	}
	if (git_quiet(r, "update-ref", "-d", WT_REF, s, NULL)) {
		/* the files are back, only the ref that saved them stays */
		repo_warn(r,
			  "warning: your files are back, but %s could not be "
			  "removed (%s); git update-ref -d %s removes it",
			  WT_REF, sb_str(&r->err), WT_REF);
		sb_reset(&r->err);
	}
out:
	free(s);
	sb_release(&idx);
	sb_release(&out);
	return rc;
}

int restore_worktree_checked(struct repo *r, bool staged, bool check,
			     char **first)
{
	return restore(r, staged, check, first, NULL, NULL);
}

/* restore_worktree's warning when another git changed the index */
static void index_changed(struct repo *r, int rc, const char *first)
{
	if (rc > 0)
		repo_warn(r,
			  "warning: your files are back, but another git "
			  "changed %s meanwhile, so it stays as that git left "
			  "it and your files from before stay saved in " WT_REF
			  "\n",
			  first);
}

int restore_worktree_restaged(struct repo *r, const struct strbuf *patch,
			      bool check, bool *unfit)
{
	char *first = NULL;
	int rc;

	*unfit = false;
	rc = restore(r, false, check, &first, patch, unfit);
	/* a file changed since: nothing was put back over it */
	if (rc > 0 && first && strcmp(first, "the index"))
		repo_warn(r,
			  "warning: %s changed meanwhile, so your files from "
			  "before stay saved in " WT_REF
			  " (git restore --source=" WT_REF
			  " --worktree -- . puts them back)\n",
			  first);
	else
		index_changed(r, rc, first);
	free(first);
	return rc < 0 ? -1 : 0;
}

void restore_files_from(struct repo *r, const char *commit, bool check)
{
	struct strbuf what = STRBUF_INIT;
	bool yours = check && !tree_is_clean(r, &what);

	if (yours || git_quiet(r, "restore", "--source", commit, "--worktree",
			       "--", ".", NULL))
		repo_warn(r,
			  "warning: the lines taken out stay in %.7s%s%s (git "
			  "restore --source=%.7s --worktree -- . puts them "
			  "back)",
			  commit, yours ? " since you changed " : "", what.buf,
			  commit);
	sb_release(&what);
}

int restore_worktree(struct repo *r, bool staged)
{
	char *first = NULL;
	int rc = restore_worktree_checked(r, staged, false, &first);

	/* another git wrote the index meanwhile: the snapshot stays */
	index_changed(r, rc, first);
	free(first);
	return rc < 0 ? -1 : 0;
}

int state_read(struct repo *r, const char *name, struct strbuf *out)
{
	char *p = carve_path(r, name);
	int rc = read_file(p, out);

	free(p);
	return rc;
}

/*
 * The file is written next to its place and renamed there, so a write
 * that fails or is cut short leaves the old content as it was. Abort and
 * continue read these files after a crash.
 */
int state_write(struct repo *r, const char *name, const char *data, size_t len)
{
	struct strbuf tmp = STRBUF_INIT;
	char *p;
	int rc;

	if (mkdir(r->carve_dir, 0777) && errno != EEXIST)
		return repo_err(r, "cannot create %s: %s", r->carve_dir,
				strerror(errno));
	p = carve_path(r, name);
	sb_addf(&tmp, "%s.tmp", p);
	rc = write_file(tmp.buf, data, len) || rename(tmp.buf, p);
	if (rc) {
		repo_err(r, "cannot write %s: %s", p, strerror(errno));
		unlink(tmp.buf);
	}
	test_point("state:write");
	free(p);
	sb_release(&tmp);
	return rc ? -1 : 0;
}

int rollback_failed(struct repo *r, const char *tip, bool retry)
{
	char *why = xstrdup(r->err.len ? sb_str(&r->err) : "git failed");

	sb_reset(&r->err);
	if (retry && tip && op_in_progress(r))
		sb_addf(&r->err,
			"could not roll back to %.7s (%s); {abort} tries again",
			tip, why);
	else if (tip)
		sb_addf(&r->err,
			"could not roll back (%s); git reset --hard %s puts "
			"the branch back",
			why, tip);
	else
		sb_addf(&r->err, "could not roll back (%s)", why);
	free(why);
	return -1;
}

void state_remove(struct repo *r)
{
	static const char *const files[] = {
		/*
		 * a move without a rebase's, before op, as a later move
		 * would take them for its own
		 */
		"fast",
		"fastpaths",
		"ita",
		"msg",
		"base",
		"mode",
		"tip",
		"COMMIT_MSG",
		"COMMIT_TEMPLATE",
		"abort-index",
		"op",
		"target",
		"fixup",
		"cached",
		"descendants",
		"phase",
		"patch",
		"after",
		"newmsg",
		"conflicted",
		"expect-index",
		"newcommit",
		"fixup-mode",
		"expect-tree",
		"rebase",
		"rollback",
		"keep-head",
		"keep-ask",
		"kept",
		"split-head",
		"snapshot",
		/* a move's */
		"how",
		"steps",
		"step",
		"pending",
		"remove",
		"add",
		"expect",
		"saved",
		"staged",
		"newnote",
		"move-todo",
		"move-index",
		"move-edit-index",
		"move-head-index",
		"target-index",
		/* a squash's */
		"squash-todo",
	};
	size_t i;

	test_point("state:remove");
	for (i = 0; i < ARRAY_SIZE(files); i++) {
		char *p = carve_path(r, files[i]);
		struct strbuf tmp = STRBUF_INIT;

		/* a crash with half of the state gone */
		if (i == ARRAY_SIZE(files) / 2)
			test_point("state:removing");
		/*
		 * and what a write cut short left, ours or the lock of git
		 * writing one of our temporary indexes
		 */
		unlink(p);
		sb_addf(&tmp, "%s.tmp", p);
		unlink(tmp.buf);
		sb_reset(&tmp);
		sb_addf(&tmp, "%s.lock", p);
		unlink(tmp.buf);
		free(p);
		sb_release(&tmp);
	}
	/* the amend! messages of a squash, squash-msg-1, -2, ... */
	for (i = 1;; i++) {
		char name[32], *p;
		int gone;

		snprintf(name, sizeof(name), "squash-msg-%zu", i);
		p = carve_path(r, name);
		gone = unlink(p);
		free(p);
		if (gone)
			break;
	}
	rmdir(r->carve_dir);
}

void carve_refs_migrate(struct repo *r)
{
	static const char *const pairs[][2] = {
		{ SPLIT_REF_OLD, SPLIT_REF },
		{ WT_REF_OLD, WT_REF },
	};
	size_t i;

	/* only the worktree whose operation it is (its state files) */
	if (!git_path_exists(r, "carve/msg") && !git_path_exists(r, "carve/op"))
		return;
	for (i = 0; i < 2; i++) {
		char *old = repo_rev(r, pairs[i][0]);

		if (old && repo_rev_status(r, pairs[i][1]) &&
		    !git_quiet(r, "update-ref", pairs[i][1], old, NULL))
			git_quiet(r, "update-ref", "-d", pairs[i][0], old,
				  NULL);
		free(old);
	}
	sb_reset(&r->err);
}

bool op_in_progress(struct repo *r)
{
	return git_path_exists(r, "carve/op") ||
	       git_path_exists(r, "carve/msg");
}

char *state_str(struct repo *r, const char *name)
{
	struct strbuf sb = STRBUF_INIT;

	if (state_read(r, name, &sb)) {
		sb_release(&sb);
		return NULL;
	}
	sb_rtrim(&sb);
	return sb_detach(&sb);
}

int state_str_set(struct repo *r, const char *name, const char *value)
{
	if (!value)
		return repo_err(r, "cannot record %s", name);
	return state_write(r, name, value, strlen(value));
}

int refuse_git_op(struct repo *r)
{
	if (git_path_exists(r, "MERGE_HEAD") ||
	    git_path_exists(r, "CHERRY_PICK_HEAD") ||
	    git_path_exists(r, "REVERT_HEAD"))
		return repo_err(r, "a merge, cherry-pick or revert is in "
				   "progress; finish or abort it first");
	return 0;
}
