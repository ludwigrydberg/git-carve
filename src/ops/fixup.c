// SPDX-License-Identifier: MIT
/*
 * fixup-to. The staged change is committed as "fixup! <subject>" and a
 * rebase squashes it into its commit, checked against the tree the series
 * must end in.
 */
#include "shared/commit.h"
#include "base/testpoint.h"
#include "change/txn.h"
#include "ops/fixup.h"
#include "read/diffscan.h"
#include "read/diffjson.h"
#include "change/patch.h"
#include "ops/series.h"
#include "read/status.h"
#include "read/diff.h"
#include "change/rename.h"
#include "ops/split.h"
#include "shared/message.h"
#include "shared/opstate.h"
#include "shared/rebase.h"
#include "base/spawn.h"
#include "base/catfile.h"
#include "base/revs.h"
#include "read/linemap.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define NOTHING_TO_MOVE_MSG "nothing staged to move into %.7s"

#define NO_STAGED_CHANGE_MSG "cannot compute the staged change"

/* Tree of `tree` with `patch` applied, through a temporary index. */
static char *tree_plus_patch(struct repo *r, const char *commit,
			     const char *patch, size_t plen, bool zero)
{
	struct strbuf envs = STRBUF_INIT, out = STRBUF_INIT, e = STRBUF_INIT;
	struct run_opts o = { .in = patch, .inlen = plen };
	char *idx = carve_path(r, "expect-index");
	struct argv a = ARGV_INIT;
	const char *env[2];
	char *res = NULL;

	/* our directory, where no operation has made it yet */
	if (mkdir(r->carve_dir, 0777) && errno != EEXIST) {
		free(idx);
		repo_err(r, "cannot create %s", r->carve_dir);
		return NULL;
	}
	unlink(idx);
	sb_addf(&envs, "GIT_INDEX_FILE=%s", idx);
	env[0] = envs.buf;
	env[1] = NULL;
	o.env = env;
	if (git_env(r, env, NULL, "read-tree", commit, NULL))
		goto out;
	argv_pushl(&a, "apply", "--cached", "--whitespace=nowarn", NULL);
	if (zero)
		argv_push(&a, "--unidiff-zero");
	argv_push(&a, "-");
	if (run_git(&a, &o, NULL, &e))
		goto out;
	if (git_env(r, env, &out, "write-tree", NULL))
		goto out;
	sb_rtrim(&out);
	res = sb_detach(&out);
out:
	unlink(idx);
	free(idx);
	argv_clear(&a);
	sb_release(&envs);
	sb_release(&out);
	sb_release(&e);
	return res;
}

/* A deletion (in commit -> HEAD) strictly inside HEAD lines [a, b]? */
static bool gap_inside(const struct fdiff *m, int a, int b)
{
	size_t i;

	for (i = 0; m && i < m->nhunks; i++) {
		const struct hunk *h = &m->hunks[i];

		if (!h->new_count && h->new_start >= a && h->new_start < b)
			return true;
	}
	return false;
}

/*
 * Apply the staged change (relative to HEAD) to commit's tree, moving
 * its hunks from HEAD's line numbers to commit's. This is exact when the
 * changed lines are the same in commit and HEAD, which is what makes
 * "fixup into an older commit" meaningful. Returns the new tree or NULL.
 */
static char *staged_change_onto(struct repo *r, const char *commit)
{
	struct strbuf raw = STRBUF_INIT, out = STRBUF_INIT, mo = STRBUF_INIT;
	struct argv a = ARGV_INIT, b = ARGV_INIT;
	struct fdiff *files = NULL, *mf = NULL;
	size_t nfiles = 0, f, h, mn = 0;
	struct strbuf ren = STRBUF_INIT;
	struct rename *rv = NULL;
	char *tree = NULL;
	size_t nr = 0, k;

	push_diff_args(&a);
	argv_pushl(&a, "-U0", "--cached", "--full-index", "HEAD", NULL);
	if (run_git(&a, NULL, &raw, NULL) ||
	    diff_parse(sb_str(&raw), raw.len, &files, &nfiles, NULL))
		goto out;
	/* a file renamed since commit has its old name there */
	if (!git_out(r, &ren, GIT_PLAIN, "diff", "-M", "--name-status", "-z",
		     "--no-color", commit, "HEAD", "--", NULL))
		nr = parse_renames(sb_str(&ren), ren.len, false, &rv);
	/*
	 * what the commits from commit to HEAD did to those files, in one
	 * -U0 diff for all
	 */
	argv_push(&b, "--literal-pathspecs");
	push_diff_args(&b);
	argv_pushl(&b, "-U0", "-M", commit, "HEAD", "--", NULL);
	for (f = 0; f < nfiles; f++) {
		const char *path = files[f].new_path;

		if (!path)
			continue;
		argv_push(&b, path);
		for (k = 0; k < nr; k++)
			if (!strcmp(rv[k].to, path))
				argv_push(&b, rv[k].from);
	}
	if (run_git(&b, NULL, &mo, NULL) ||
	    diff_parse(sb_str(&mo), mo.len, &mf, &mn, NULL))
		goto out;
	for (f = 0; f < nfiles; f++) {
		const struct fdiff *fd = &files[f];
		const char *path = fd->new_path;
		const char *opath = path;
		struct fdiff *m = NULL;
		bool ok = true;
		size_t i;

		if (!path || fd->binary || fd->is_new || fd->is_deleted ||
		    fd->is_rename || fd->mode_change || !fd->nhunks)
			goto out;
		for (k = 0; path && k < nr; k++)
			if (!strcmp(rv[k].to, path))
				opath = rv[k].from;
		/* the file's diff since commit, under its name in HEAD */
		for (i = 0; i < mn && !m; i++)
			if (mf[i].new_path && !strcmp(mf[i].new_path, path))
				m = &mf[i];
		if (m && (m->is_new || m->is_deleted || m->binary))
			ok = false;
		sb_addf(&out, "diff --git a/%s b/%s\n--- a/%s\n+++ b/%s\n",
			opath, opath, opath, opath);
		for (h = 0; ok && h < fd->nhunks; h++) {
			const struct hunk *hk = &fd->hunks[h];
			int s = hk->old_start, c = hk->old_count, s2, x, j;

			if (c) {
				s2 = fdiff_map_line(m, s);
				for (x = s; x < s + c && ok; x++)
					if (fdiff_map_line(m, x) !=
					    s2 + (x - s))
						ok = false;
				if (gap_inside(m, s, s + c - 1))
					ok = false;
			} else {
				s2 = s ? fdiff_map_line(m, s) : 0;
			}
			if (!ok || s2 < 0) {
				ok = false;
				break;
			}
			sb_addf(&out, "@@ -%d,%d +%d,%d @@\n", s2, c,
				hk->new_start + (s2 - s), hk->new_count);
			for (j = 0; j < (int)hk->nlines; j++) {
				const struct dline *d = &hk->lines[j];

				sb_addch(&out, d->op);
				sb_add(&out, d->text, d->len);
				sb_addch(&out, '\n');
				if (d->no_eol)
					sb_adds(&out, NO_EOL_MARKER);
			}
		}
		if (!ok)
			goto out;
	}
	tree = tree_plus_patch(r, commit, out.buf, out.len, true);
out:
	fdiff_free_array(mf, mn);
	argv_clear(&b);
	sb_release(&mo);
	fdiff_free_array(files, nfiles);
	free_renames(rv, nr);
	sb_release(&ren);
	argv_clear(&a);
	sb_release(&raw);
	sb_release(&out);
	return tree;
}

/*
 * Whether, with files saved to put back (WT_REF), a tracked file or the
 * index is no longer HEAD's: another program wrote it while the rebase
 * ran. *first is the first such path.
 */
static bool changed_meanwhile(struct repo *r, char **first)
{
	char *saved = repo_rev(r, WT_REF);
	struct strbuf out = STRBUF_INIT;
	bool changed = false;

	*first = NULL;
	if (saved &&
	    !git_out(r, &out, "--no-optional-locks", "status", "--porcelain",
		     "-z", "--untracked-files=no", NULL) &&
	    out.len > 3) {
		changed = true;
		*first = xstrdup(out.buf + 3);
	}
	free(saved);
	sb_release(&out);
	return changed;
}

int fixup_finish(struct repo *r)
{
	char *target = state_str(r, "target"), *fixup = state_str(r, "fixup");
	char *expect = state_str(r, "expect-tree"), *cached;
	char *conflicted = state_str(r, "conflicted");
	char *now = repo_rev(r, "HEAD^{tree}");
	char *tip = state_str(r, "tip");
	int rc = 0;

	cached = state_str(r, "cached");
	if (expect && now && strcmp(expect, now)) {
		if (!conflicted && tip) {
			/*
			 * Git merged cleanly, but the series does not end
			 * in "old tip + change". Typically the change
			 * touches lines the target does not have, which a
			 * later commit added, and the merge dropped it.
			 * Undo.
			 */
			char *op = state_str(r, "op");
			bool squash;

			squash = op && !strcmp(op, "squash");

			free(op);
			/* abort finishes a rollback that fails half way */
			if (state_str_set(r, "rollback", "1")) {
				rc = rollback_failed(r, tip, false);
				goto out;
			}
			if (git_quiet(r, "reset", "-q", "--hard", tip, NULL) ||
			    restore_worktree(r,
					     cached && !strcmp(cached, "1"))) {
				rc = rollback_failed(r, tip, true);
				goto out;
			}
			state_remove(r);
			if (squash) {
				rc = repo_err(r, "the squash changed the "
						 "content of the series; "
						 "nothing was changed");
				goto out;
			}
			rc = repo_err(r,
				      "cannot move the change into %.7s: "
				      "some of the selected lines are not "
				      "in it as they are in HEAD (a later "
				      "commit added or changed them); "
				      "nothing was changed",
				      target);
			goto out;
		}
		repo_warn(r,
			  "warning: after your conflict resolution the "
			  "series ends in a different tree than the old "
			  "tip plus the change (old tip: %.7s)",
			  tip);
	}
	/*
	 * After fixup-to the staged change is in the commit and the index
	 * is HEAD. After squash the index is as it was, with the same
	 * content below it.
	 */
	{
		char *op = state_str(r, "op");
		char *first = NULL;
		bool squash;

		squash = op && !strcmp(op, "squash");

		free(op);
		/*
		 * a file saved or a stage made by another program while the
		 * rebase ran: putting the files back would lose it, so they
		 * stay saved for the user to put back
		 */
		test_point("fixup:restore");
		if (changed_meanwhile(r, &first)) {
			repo_warn(
				r,
				"warning: the change is in the series, but %s "
				"changed while it ran, so your files from "
				"before stay saved in " WT_REF
				" (git stash apply " WT_REF
				" puts them back)\n",
				first);
			free(first);
			state_remove(r);
			goto out;
		}
		/* the series is done, and abort would undo it */
		if (restore_worktree(r, squash))
			rc = repo_err(r, "the change is in the series, but "
					 "your files could not be put back; "
					 "they are saved in " WT_REF);
	}
	state_remove(r);
out:
	free(target);
	free(fixup);
	free(tip);
	free(expect);
	free(cached);
	free(conflicted);
	free(now);
	return rc;
}

/*
 * After the rebase of a fixup-to ran (run_rebase's rc): stopped on a
 * conflict (1), not started (put back, -1), or done and checked.
 */
/*
 * The paths the caller staged on a clean index (was_clean), both of a
 * rename, to unstage again on failure: only these, so that what another
 * git stages meanwhile stays staged.
 */
static void ours_staged(struct repo *r, bool was_clean, struct argv *ours)
{
	struct strbuf out = STRBUF_INIT;
	const char *p, *end;

	/* a transaction of the caller knows exactly, and txn_revert uses it */
	if (r->txn_keep)
		return;
	if (!was_clean || git_out(r, &out, "diff", "--cached", "--name-only",
				  "--no-renames", "-z", NULL)) {
		sb_release(&out);
		return;
	}
	for (p = sb_str(&out), end = p + out.len; p < end; p += strlen(p) + 1)
		if (*p)
			argv_push(ours, p);
	sb_release(&out);
}

/*
 * What the caller staged for the fixup unstaged again, as if nothing had
 * happened: its transaction taken back while the index is what it left,
 * else what ours_staged found.
 */
static void unstage_ours(struct repo *r, const struct argv *ours)
{
	if (r->txn_keep) {
		struct strbuf keep = STRBUF_INIT;

		sb_add(&keep, sb_str(&r->err), r->err.len);
		if (txn_revert(r))
			repo_warn(r, "warning: the lines stay staged: %s\n",
				  sb_str(&r->err));
		else
			r->untouched = true;
		sb_reset(&r->err);
		sb_add(&r->err, sb_str(&keep), keep.len);
		sb_release(&keep);
		return;
	}
	if (!ours->n)
		return;
	if (!unstage_files(r, (const char *const *)ours->v, ours->n))
		r->untouched = true;
}

/*
 * HEAD and its tree as the rewrite ended, read before the cleanup of
 * fixup_finish (whose hooks may change the index or make HEAD unreadable
 * for a moment), for the undo entry (op_head, op_index): fixup_finish
 * checks that tree and resets the index to it. No stamp: undo compares the
 * trees. Unreadable, the operation records no entry (op_lost).
 */
static void own_end_state(struct repo *r)
{
	free(r->op_head);
	free(r->op_index);
	free(r->op_stamp);
	r->op_stamp = NULL;
	r->op_head = repo_rev(r, "HEAD");
	r->op_index = r->op_head ? repo_rev(r, "HEAD^{tree}") : NULL;
	r->op_lost = !r->op_head || !r->op_index;
}

static int fixup_ran(struct repo *r, int rc)
{
	if (rc == 1)
		return rebase_stopped(r, "moving the change");
	if (rc < 0) {
		series_abort(r);
		return -1;
	}
	/* the states the undo entry holds, taken as the rewrite ends */
	own_end_state(r);
	rc = fixup_finish(r);
	/* a rollback in it: no end state of the rewrite to hold */
	if (rc) {
		free(r->op_head);
		free(r->op_index);
		r->op_head = r->op_index = NULL;
		r->op_lost = false;
	}
	return rc;
}

int fixup_commit(struct repo *r, const char *commit, const struct fixup_opts *o)
{
	struct strbuf msg = STRBUF_INIT, body = STRBUF_INIT;
	char *full = NULL, *subject = NULL, *path = NULL;
	bool edit = o->amend && !o->message && !o->file;
	struct argv a = ARGV_INIT, ours = ARGV_INIT;
	struct run_opts ro = { .tty = true };
	struct strbuf err = STRBUF_INIT;
	int rc = -1;

	ours_staged(r, o->was_clean, &ours);
	if (check_series_commit(r, commit, &full))
		goto out;
	if (!o->amend) {
		/* "fixup! <subject>", as git commit makes it */
		argv_push(&a, "commit");
		if (o->quiet)
			argv_push(&a, "-q");
		argv_pushl(&a, "--fixup", full, NULL);
		goto run;
	}
	/*
	 * "amend! <subject>" and then the commit's new message, either
	 * given or the commit's own in the editor. git 2.32's
	 * --fixup=amend: makes the same, and it is written here for older
	 * git. Its content is what is staged, which may be nothing.
	 */
	subject = series_subject(r, full);
	if (o->message) {
		sb_adds(&body, o->message);
	} else if (o->file) {
		if (read_file(o->file, &body)) {
			repo_err(r, "cannot read %s", o->file);
			goto out;
		}
	} else if (repo_commit_message(r, full, &body)) {
		goto out;
	}
	sb_rtrim(&body);
	sb_addf(&msg, "amend! %s\n\n%s\n", subject, sb_str(&body));
	if (state_write(r, "COMMIT_MSG", msg.buf, msg.len))
		goto out;
	path = carve_path(r, "COMMIT_MSG");
	if (edit) {
		/* only git's notes go (below the scissors): #define stays */
		char cc[32];

		snprintf(cc, sizeof(cc), "core.commentChar=%c",
			 commit_comment_char(r));
		argv_pushl(&a, "-c", cc, "commit", "--cleanup=scissors", "-e",
			   NULL);
	} else {
		argv_push(&a, "commit");
	}
	if (o->quiet)
		argv_push(&a, "-q");
	argv_pushl(&a, "--allow-empty", "-F", path, NULL);
run:
	if (run_git(&a, &ro, NULL, &err)) {
		/*
		 * git commit says why. Nothing staged is said plainly, and
		 * only now, which saves a git when it works.
		 */
		if (!o->amend && !have_staged(r)) {
			repo_err(r, "nothing staged for a fixup of %.7s", full);
		} else {
			repo_err(r, "git commit failed");
			repo_err_detail(r, &err);
		}
		goto out;
	}
	rc = 0;
out:
	/* what the caller staged for it goes back */
	if (rc)
		unstage_ours(r, &ours);
	if (path)
		unlink(path);
	argv_clear(&a);
	argv_clear(&ours);
	sb_release(&err);
	sb_release(&msg);
	sb_release(&body);
	free(full);
	free(subject);
	free(path);
	return rc;
}

/*
 * Record a fixup of the staged change into full about to start, with the
 * tip to replay, the change and the tree it makes.
 */
static int fixup_record(struct repo *r, const char *full, const char *head,
			bool was_clean, const struct strbuf *patch)
{
	/* of exactly the staging the caller published, when it is known */
	char *expect = repo_index_bound(r) ? txn_made_tree(r) :
					     git_line(r, "write-tree", NULL);
	int rc = -1;

	if (!expect || state_str_set(r, "op", "fixup") ||
	    state_str_set(r, "target", full) || state_str_set(r, "tip", head) ||
	    state_str_set(r, "cached", was_clean ? "0" : "1") ||
	    state_str_set(r, "expect-tree", expect) ||
	    state_write(r, "patch", patch->buf, patch->len))
		goto out;
	rc = 0;
out:
	free(expect);
	return rc;
}

/*
 * A fixup that failed. Once the work tree is saved (begun) abort undoes
 * it all, before that only its files and what the caller staged go.
 */
/*
 * A fixup refused before it changed anything: what the caller staged for
 * it goes back, and with nothing staged by it, nothing was done, so it
 * records no undo entry.
 */
static void refused(struct repo *r, const struct argv *ours)
{
	bool owned = r->txn_keep || ours->n;

	unstage_ours(r, ours);
	if (!owned)
		r->untouched = true;
}

static void fixup_failed(struct repo *r, bool begun, const struct argv *ours)
{
	if (begun) {
		series_abort(r);
		return;
	}
	state_remove(r);
	refused(r, ours);
}

/*
 * Whether the index is what the caller's staging published, when it was
 * a transaction (txn_keep): else another git staged since, and that would
 * go into the commit with the lines.
 */
static bool still_made(struct repo *r)
{
	const struct strbuf *bound = repo_index_bound(r);
	struct index_copy made = INDEX_COPY_INIT;
	bool same;

	if (!bound)
		return true;
	sb_add(&made.data, bound->buf, bound->len);
	made.exists = true;
	same = index_still(r, &made);
	index_copy_release(&made);
	return same;
}

/* The bound index of txn_begin_bound given up, GIT_INDEX_FILE back. */
static void end_bound(struct repo *r, struct txn *t, bool *in)
{
	bool untouched = r->untouched;

	if (!*in)
		return;
	txn_abort(r, t);
	/* only a copy for reading */
	r->untouched = untouched;
	*in = false;
}

/*
 * The last point where a fixup can be refused with nothing done: the
 * index must still be what the change was read from (seen). After it the
 * work tree is saved and the rebase begins, which abort takes back.
 */
static int handoff(struct repo *r, const struct index_copy *seen)
{
	test_point("fixup:handoff");
	if (!index_still(r, seen) || !still_made(r))
		return repo_err(r, INDEX_CHANGED_MSG);
	return 0;
}

/* The staged change into HEAD (head), all or nothing. */
static int amend_into(struct repo *r, const char *head)
{
	char *made;

	if (commit_amend_owned(r, head, NULL, NULL, &made))
		return -1;
	free(made);
	return 0;
}

/*
 * fixup-to while splitting HEAD: only into the commit below the split
 * (HEAD), a part of the split commit that belongs there. Older ones wait
 * until the split is finished.
 */
static int into_split_base(struct repo *r, const char *commit,
			   const struct argv *ours)
{
	char *t = resolve_commit(r, commit);
	char *h = repo_rev(r, "HEAD");
	bool below;

	below = t && h && !strcmp(t, h);

	free(h);
	if (below && !still_made(r)) {
		free(t);
		repo_err(r, INDEX_CHANGED_MSG);
		unstage_ours(r, ours);
		return -1;
	}
	/* the commit asked for, which must still be HEAD */
	if (below && !split_amend_base(r, t)) {
		free(t);
		return 0;
	}
	free(t);
	if (!below)
		repo_err(r, "while splitting, a change can only go into "
			    "the commit below the split (HEAD); finish "
			    "the split first");
	unstage_ours(r, ours);
	return -1;
}

int fixup_to(struct repo *r, const char *commit, bool was_clean)
{
	struct strbuf patch = STRBUF_INIT, seq = STRBUF_INIT, msg = STRBUF_INIT;
	char *full = NULL, *head = NULL, *fix = NULL, *tree = NULL,
	     *subject = NULL;
	struct argv a = ARGV_INIT, ours = ARGV_INIT;
	struct index_copy seen = INDEX_COPY_INIT;
	bool begun = false, in_bound = false;
	struct txn bound = TXN_INIT;
	int rc = -1, bound_rc;

	ours_staged(r, was_clean, &ours);
	if (!repo_rev_status(r, SPLIT_REF)) {
		int rc_split = into_split_base(r, commit, &ours);

		argv_clear(&ours);
		return rc_split;
	}
	if (check_series_commit(r, commit, &full))
		goto unstage;
	head = repo_rev(r, "HEAD");
	if (!head) {
		repo_err(r, "cannot read HEAD");
		goto unstage;
	}
	if (!strcmp(head, full)) {
		/* the target is HEAD, a plain amend */
		if (!have_staged(r)) {
			repo_err(r, NOTHING_TO_MOVE_MSG, full);
			goto unstage;
		}
		if (amend_into(r, head))
			goto unstage;
		rc = 0;
		goto out;
	}

	/*
	 * the change to move, as a patch against HEAD, from the index the
	 * operation is bound to when it is (txn_begin_bound): the live one
	 * is only checked at the hand-off
	 */
	bound_rc = txn_begin_bound(r, &bound);
	if (bound_rc < 0)
		goto unstage;
	in_bound = !bound_rc;
	push_diff_args(&a);
	argv_pushl(&a, "--cached", "--binary", "--full-index", NULL);
	if (run_git(&a, NULL, &patch, NULL)) {
		repo_err(r, NO_STAGED_CHANGE_MSG);
		goto unstage;
	}
	/* the diff tells, without a git diff-index before it */
	if (!patch.len) {
		repo_err(r, NOTHING_TO_MOVE_MSG, full);
		goto unstage;
	}
	if (fixup_record(r, full, head, was_clean, &patch) ||
	    index_save(r, &seen))
		goto fail;

	/*
	 * Preferably build "target + change" directly and put it right
	 * after the target. Then only later commits that really touch the
	 * same lines can conflict. If the change does not apply to the
	 * target's tree, fall back to "commit --fixup" and autosquash.
	 */
	test_point("fixup:onto");
	tree = staged_change_onto(r, full);
	end_bound(r, &bound, &in_bound);
	subject = series_subject(r, full);
	if (tree) {
		sb_addf(&msg, "fixup! %s", subject);
		fix = NULL;
		{
			struct strbuf out = STRBUF_INIT;

			if (git_in(r, msg.buf, msg.len, &out, "commit-tree",
				   tree, "-p", full, NULL)) {
				sb_release(&out);
				goto fail;
			}
			sb_rtrim(&out);
			fix = sb_detach(&out);
		}
		if (state_str_set(r, "fixup", fix) ||
		    state_str_set(r, "fixup-mode", "direct"))
			goto fail;
		/* the change now travels in the rebase */
		if (handoff(r, &seen) || save_worktree(r) < 0)
			goto fail;
		begun = true;
		if (git_quiet(r, "reset", "-q", "--hard", NULL))
			goto fail;
		sb_addf(&seq,
			"awk -v c=%s -v f=%s '{ print } "
			"($1 == \"pick\" || $1 == \"p\") && index(c, $2) == 1 "
			"{ print \"fixup \" f }' \"$1\" >\"$1.carve\" && "
			"mv \"$1.carve\" \"$1\" #",
			full, fix);
		rc = rebase_from(r, full, seq.buf, false);
	} else {
		if (handoff(r, &seen) || save_worktree(r) < 0)
			goto fail;
		begun = true;
		if (git_quiet(r, "commit", "-q", "--fixup", full, NULL))
			goto fail;
		fix = repo_rev(r, "HEAD");
		if (state_str_set(r, "fixup", fix) ||
		    state_str_set(r, "fixup-mode", "autosquash") ||
		    git_quiet(r, "reset", "-q", "--hard", NULL))
			goto fail;
		rc = rebase_from(r, full, NULL, true);
	}
	rc = fixup_ran(r, rc);
	goto out;
fail:
	end_bound(r, &bound, &in_bound);
	fixup_failed(r, begun, &ours);
	rc = -1;
	goto out;
unstage:
	end_bound(r, &bound, &in_bound);
	refused(r, &ours);
out:
	free(full);
	free(head);
	free(fix);
	free(tree);
	free(subject);
	argv_clear(&a);
	argv_clear(&ours);
	index_copy_release(&seen);
	sb_release(&patch);
	sb_release(&seq);
	sb_release(&msg);
	return rc;
}

char *change_tree_onto(struct repo *r, const char *commit)
{
	return staged_change_onto(r, commit);
}

int fixup_trees(struct repo *r, char *const *targets, char *const *trees,
		size_t n, bool was_clean)
{
	struct strbuf patch = STRBUF_INIT, seq = STRBUF_INIT,
		      pairs = STRBUF_INIT;
	struct argv a = ARGV_INIT, ours = ARGV_INIT;
	struct index_copy seen = INDEX_COPY_INIT;
	bool begun = false, in_bound = false;
	char *full = NULL, *head = NULL;
	struct txn bound = TXN_INIT;
	int rc = -1, run_rc;
	size_t i;

	ours_staged(r, was_clean, &ours);
	/* targets[0], the oldest, is where the rebase starts */
	if (!n || check_series_commit(r, targets[0], &full))
		goto unstage;
	head = repo_rev(r, "HEAD");
	/* from the bound index, as fixup_to reads it */
	run_rc = txn_begin_bound(r, &bound);
	if (run_rc < 0)
		goto unstage;
	in_bound = !run_rc;
	push_diff_args(&a);
	argv_pushl(&a, "--cached", "--binary", "--full-index", NULL);
	run_rc = head ? run_git(&a, NULL, &patch, NULL) : -1;
	end_bound(r, &bound, &in_bound);
	if (run_rc || !patch.len) {
		repo_err(r, NO_STAGED_CHANGE_MSG);
		goto unstage;
	}
	if (fixup_record(r, full, head, was_clean, &patch) ||
	    state_str_set(r, "fixup-mode", "direct") || index_save(r, &seen))
		goto fail;
	/* every target + its change, a commit to go right after it */
	for (i = 0; i < n; i++) {
		struct strbuf msg = STRBUF_INIT, id = STRBUF_INIT;
		char *subject = series_subject(r, targets[i]);
		int frc;

		sb_addf(&msg, "fixup! %s", subject);
		frc = git_in(r, msg.buf, msg.len, &id, "commit-tree", trees[i],
			     "-p", targets[i], NULL);
		sb_rtrim(&id);
		if (!frc)
			sb_addf(&pairs, "%s%s:%s", i ? " " : "", targets[i],
				id.buf);
		if (!frc && !i)
			frc = state_str_set(r, "fixup", id.buf);
		free(subject);
		sb_release(&msg);
		sb_release(&id);
		if (frc)
			goto fail;
	}
	if (handoff(r, &seen) || save_worktree(r) < 0)
		goto fail;
	begun = true;
	if (git_quiet(r, "reset", "-q", "--hard", NULL))
		goto fail;
	/* after the pick of each target its fixup, in one rebase for all */
	sb_addf(&seq,
		"awk -v p='%s' 'BEGIN { n = split(p, kv, \" \") } { print } "
		"$1 == \"pick\" || $1 == \"p\" { for (i = 1; i <= n; i++) "
		"{ split(kv[i], x, \":\"); if (index(x[1], $2) == 1) "
		"print \"fixup \" x[2] } }' \"$1\" >\"$1.carve\" && "
		"mv \"$1.carve\" \"$1\" #",
		pairs.buf);
	rc = rebase_from(r, full, seq.buf, false);
	rc = fixup_ran(r, rc);
	goto out;
fail:
	fixup_failed(r, begun, &ours);
	rc = -1;
	goto out;
unstage:
	refused(r, &ours);
out:
	free(full);
	free(head);
	argv_clear(&a);
	argv_clear(&ours);
	index_copy_release(&seen);
	sb_release(&patch);
	sb_release(&seq);
	sb_release(&pairs);
	return rc;
}

int fixup_to_lines(struct repo *r, const char *commit, const struct line_sel *v,
		   size_t n)
{
	struct index_copy clean = INDEX_COPY_INIT;
	int rc;

	if (!n)
		return repo_err(r, "no lines to move");
	/* the index checked as clean, read before the check */
	if (index_save(r, &clean))
		return -1;
	if (have_staged(r)) {
		index_copy_release(&clean);
		r->untouched = true;
		return repo_err(r, "the index already has staged changes; "
				   "commit them, unstage them, or move what "
				   "is staged");
	}
	test_point("fixup:staging");
	/* the index before the lines, to take back if the fixup fails */
	r->txn_keep = true;
	rc = stage_batch(r, v, n, PATCH_STAGE);
	/*
	 * staged onto another index than the one checked: what another git
	 * staged would go into the commit with the lines
	 */
	if (!rc && (r->txn_had_index != clean.exists ||
		    r->txn_was.len != clean.data.len ||
		    memcmp(r->txn_was.buf, clean.data.buf, clean.data.len))) {
		struct argv none = ARGV_INIT;

		rc = repo_err(r, INDEX_CHANGED_MSG);
		unstage_ours(r, &none);
	}
	index_copy_release(&clean);
	test_point("fixup:staged");
	if (!rc)
		rc = fixup_to(r, commit, true);
	repo_txn_unkeep(r);
	return rc;
}

int fixup_to_staged(struct repo *r, const char *commit, const char *expect)
{
	bool untouched = r->untouched;
	struct txn t = TXN_INIT;
	int rc = 0;

	/*
	 * The id checked on a copy of the index, and that copy's bytes what
	 * the amend must start from (shared/commit.h, handoff): the check and
	 * what is moved are one index, whatever another git writes meanwhile.
	 */
	/* no copy of the index, nothing done: no undo entry */
	if (txn_begin(r, &t)) {
		r->untouched = true;
		return -1;
	}
	test_point("fixup:checking");
	if (expect) {
		struct diff_opts o = DIFF_OPTS_INIT;
		char id[FDIFF_ID_LEN + 1];
		struct fdiff *fds = NULL;
		size_t n = 0;

		rc = load_diff_all(r, true, &o, &fds, &n);
		if (!rc)
			fdiffs_id(fds, n, id);
		fdiff_free_array(fds, n);
		if (!rc && strcmp(id, expect))
			rc = repo_err(r, "what is staged: " STALE_DIFF_MSG);
	}
	if (!rc) {
		sb_add(&r->index_bound, t.start.data.buf, t.start.data.len);
		r->index_bound_set = true;
		/* its undo entry starts from this index, not undo's own */
		free(r->op_before);
		r->op_before = txn_start_tree(r, &t);
	}
	/* the copy only served the check */
	txn_abort(r, &t);
	/* a refused check did nothing, and records no undo entry */
	if (rc)
		return -1;
	r->untouched = untouched;
	rc = fixup_to(r, commit, false);
	repo_txn_unkeep(r);
	return rc;
}
