// SPDX-License-Identifier: MIT
/*
 * Changes to any commit of the series, through one rebase (move.h).
 * Moving, dropping, editing and rewording share the steps of that rebase
 * and its rollback, which keeps them in one module.
 */
#include "ops/move.h"
#include "shared/publish.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#include "read/diff.h"
#include "read/linesonce.h"
#include "change/index.h"
#include "change/patch.h"
#include "change/treebuild.h"
#include "ops/series.h"
#include "ops/split.h"
#include "ops/movefast.h"
#include "shared/treecheck.h"
#include "shared/commit.h"
#include "shared/message.h"
#include "read/status.h"
#include "shared/opstate.h"
#include "shared/rebase.h"
#include "shared/cdiff.h"
#include "base/spawn.h"
#include "base/catfile.h"
#include "base/revs.h"
#include "base/testpoint.h"
#include "read/selection.h"

#define WT_KEPT_MSG                                                            \
	"the lines stay in your work tree (git apply could not take them out " \
	"there, your edits may touch them)"
#define WHOLE_COMMIT_MSG \
	"that is all the commit changes: nothing would be left of it"
#define TAKEN_OUT_MSG "taken out of %.7s into the work tree"

/*
 * The state in $GIT_DIR/carve while a move runs.
 *
 *   op        "move"
 *   tip       HEAD before it
 *   how       out, drop, into, new or reword
 *   path      the file, not for reword
 *   steps     one line per break of the todo, "amend-remove", "amend-add",
 *             "new" or "reword", in the order the rebase gets there
 *   step      how many of them are done
 *   pending   a step whose patch conflicted, finished once resolved
 *   remove    the patch that takes the lines out, applied reversed
 *   add       the patch that puts them in, applied as it is
 *   newmsg    the message of a new commit or a reword, "" for the editor
 *   newnote   the lines and where from, for the editor of a new commit
 *   expect    the tip's tree the move must end with, "" when not known
 *   conflicted  set once a conflict was resolved by hand, which is then
 *             not checked
 *   saved     "1" when the work tree was saved (WT_REF)
 *   staged    what was staged then, as a patch on tip, to stage again
 */

/* What is staged, as a patch on HEAD, into the state file staged. */
static int save_staged(struct repo *r)
{
	struct strbuf patch = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	int rc;

	argv_push(&a, "--literal-pathspecs");
	push_diff_args(&a);
	argv_pushl(&a, "--cached", "--binary", "--full-index", NULL);
	rc = git_argv(r, &a, &patch, NULL);
	argv_clear(&a);
	if (!rc)
		rc = state_write(r, "staged", patch.buf, patch.len);
	sb_release(&patch);
	return rc;
}

static bool move_in_progress(struct repo *r)
{
	struct strbuf op = STRBUF_INIT;
	bool res;

	res = !state_read(r, "op", &op) && !strncmp(sb_str(&op), "move", 4);

	sb_release(&op);
	return res;
}

/*
 * git apply of the state file name to the index and work tree, 3-way where
 * the lines' surroundings changed. Returns 1 when it left conflicts to
 * resolve.
 */
static int apply_state(struct repo *r, const char *name, bool reverse)
{
	struct strbuf patch = STRBUF_INIT, e = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	struct run_opts o = { 0 };
	int rc;

	if (state_read(r, name, &patch))
		return repo_err(r, "the move lost its patch (%s)", name);
	o.in = patch.buf;
	o.inlen = patch.len;
	argv_pushl(&a, GIT_APPLY_PLAIN, "apply", "--index", "--3way", NULL);
	if (reverse)
		argv_push(&a, "--reverse");
	argv_pushl(&a, "--whitespace=nowarn", "-", NULL);
	rc = run_git(&a, &o, NULL, &e);
	/*
	 * Stat data that only looks changed, as on another file system or
	 * in a copy, makes git apply --index refuse before it changes
	 * anything. Then the index is refreshed and it tries again. The
	 * rebase has just written the index, so that is rare and the
	 * refresh of the whole index is saved.
	 */
	if (rc && strstr(sb_str(&e), "does not match index")) {
		git_status_of(r, "update-index", "-q", "--refresh", NULL);
		sb_reset(&e);
		rc = run_git(&a, &o, NULL, &e);
	}
	if (rc && count_conflicts(r) > 0)
		rc = 1;
	else if (rc && (strstr(sb_str(&e), "does not apply") ||
			strstr(sb_str(&e), "lacks the necessary blob")))
		/* no 3-way either, the lines' context is not there */
		rc = repo_err(r,
			      "the lines do not apply to the commit there: "
			      "the lines around them differ (a commit between "
			      "changes them); nothing changed");
	else if (rc)
		rc = git_fail(r, "git apply", &e);
	argv_clear(&a);
	sb_release(&patch);
	sb_release(&e);
	return rc;
}

/* Commit a step's result, as an amend, a new commit or a new message. */
static int commit_step(struct repo *r, const char *step)
{
	struct commit_opts co = { .checked = true };
	char *note = NULL;
	char *msg;
	int rc;

	if (!strncmp(step, "amend", 5))
		return git_env(r, git_quiet_editor, NULL, "commit", "-q",
			       "--amend", "--no-edit", "--allow-empty", NULL) ?
			       -1 :
			       0;
	msg = state_str(r, "newmsg");
	co.message = msg && *msg ? msg : NULL;
	if (!strcmp(step, "new")) {
		note = state_str(r, "newnote");
		co.note = note && *note ? note : NULL;
	}
	co.quiet = true;
	co.signoff = config_signoff(r);
	co.amend = !strcmp(step, "reword");
	rc = carve_commit(r, &co);
	free(msg);
	free(note);
	return rc;
}

/*
 * The step at the break the rebase stands at. Returns 1 when it stopped
 * there.
 */
static int do_step(struct repo *r, const char *step)
{
	int rc = 0;

	test_point("move:step");
	if (!strcmp(step, "amend-remove"))
		rc = apply_state(r, "remove", true);
	else if (!strcmp(step, "amend-add") || !strcmp(step, "new"))
		rc = apply_state(r, "add", false);
	if (rc == 1) {
		state_str_set(r, "pending", step);
		state_str_set(r, "conflicted", "1");
		repo_err(r,
			 "the lines conflict with the commit there: resolve, "
			 "stage, then {finish} to continue or {abort} to "
			 "give up");
		return 1;
	}
	if (rc)
		return -1;
	if (commit_step(r, step))
		return -1;
	/*
	 * A commit left empty is no move but a drop. Checked on the amended
	 * commit, as one git that reads no index, and the failed step rolls
	 * it all back.
	 */
	if (!strcmp(step, "amend-remove")) {
		struct strbuf trees = STRBUF_INIT;
		bool all = false;
		const char *nl;

		if (!git_out(r, &trees, "rev-parse", "HEAD^{tree}",
			     "HEAD^^{tree}", NULL) &&
		    (nl = strchr(sb_str(&trees), '\n')))
			all = !strncmp(sb_str(&trees), nl + 1,
				       (size_t)(nl - sb_str(&trees)));
		sb_release(&trees);
		if (all)
			return repo_err(r,
					"those are all the commit's changes: "
					"nothing would be left of it");
	}
	return 0;
}

/* The last command the rebase did was a "break" (one of ours). */
static bool at_break(struct repo *r)
{
	char *p = repo_git_path_dup(r, "rebase-merge/done");
	struct strbuf done = STRBUF_INIT;
	bool res = false;

	if (p && !read_file(p, &done)) {
		const char *l;

		sb_rtrim(&done);
		l = strrchr(sb_str(&done), '\n');
		l = l ? l + 1 : sb_str(&done);
		res = !strcmp(l, "break") || !strcmp(l, "b");
	}
	free(p);
	sb_release(&done);
	return res;
}

/* The tip's tree the move should make, into *out ("" : not known). */
static void expected_tree(struct repo *r, const char *tip, bool index_is_tip,
			  int change, struct strbuf *out)
{
	struct strbuf envs = STRBUF_INIT, patch = STRBUF_INIT;
	char *idx = carve_path(r, "move-index");
	const char *env[] = { NULL, NULL };

	sb_reset(out);
	unlink(idx);
	sb_addf(&envs, "GIT_INDEX_FILE=%s", idx);
	env[0] = envs.buf;
	if (index_is_tip) {
		/*
		 * Nothing staged: a copy of the index is the tip, without a
		 * read-tree of the whole tree. Its stat data does not
		 * matter, only its entries are used.
		 */
		struct strbuf data = STRBUF_INIT;
		char *cur = repo_index_path(r);
		int bad;

		bad = !cur || read_file(cur, &data) ||
		      write_file(idx, data.buf, data.len);
		free(cur);
		sb_release(&data);
		if (bad)
			goto out;
	} else if (git_env(r, env, NULL, "read-tree", tip, NULL)) {
		goto out;
	}
	/* the lines gone from the tip (1), or changed in it (2) */
	if (change && (state_read(r, change == 1 ? "remove" : "add", &patch) ||
		       apply_lines(r, env, tip, &patch, change == 1)))
		goto out;
	git_env(r, env, out, "write-tree", NULL);
	sb_rtrim(out);
out:
	sb_reset(&r->err);
	unlink(idx);
	free(idx);
	sb_release(&envs);
	sb_release(&patch);
}

/*
 * The last step of an edit or a drop with your files saved, after they are
 * back: the lines change in the files too, and your edits stay. again
 * when a fresh start finishes a move killed around it, where the lines may
 * have changed already.
 */
static void lines_in_worktree(struct repo *r, const char *how, bool again)
{
	bool drop = how && !strcmp(how, "drop");
	struct strbuf patch = STRBUF_INIT;
	struct run_opts o = { 0 };
	struct argv a = ARGV_INIT;

	if (!how || (!drop && strcmp(how, "edit")) ||
	    state_read(r, drop ? "remove" : "add", &patch))
		goto out;
	o.in = patch.buf;
	o.inlen = patch.len;
	argv_pushl(&a, "apply", "--whitespace=nowarn", "-", NULL);
	if (drop)
		argv_push(&a, "--reverse");
	if (!run_git(&a, &o, NULL, NULL))
		goto out;
	argv_clear(&a);
	/* done already, when the other way round applies */
	argv_pushl(&a, "apply", "--check", "-", NULL);
	if (!drop)
		argv_push(&a, "--reverse");
	if (again && !run_git(&a, &o, NULL, NULL))
		goto out;
	repo_warn(r, drop ? WT_KEPT_MSG :
			    "your work tree has the lines as they were (git "
			    "apply could not change them there, your edits "
			    "may touch them)");
out:
	argv_clear(&a);
	sb_release(&patch);
}

/* Back to where the move started, the work tree as it was. */
/*
 * Back to the tip with your files as they were. It stops at the first
 * step that fails and keeps the state, and move_abort runs these steps
 * again. When it works, the error that made it roll back stays.
 */
static int roll_back(struct repo *r)
{
	char *err = xstrdup(sb_str(&r->err));
	bool dirty, untouched, done;
	char *tip, *saved;
	int rc = 0;

	if (move_fast_pending(r)) {
		/* a move without a rebase, finished or undone by its state */
		rc = move_fast_recover(r, &done);
		if (!rc) {
			sb_reset(&r->err);
			sb_adds(&r->err, err);
		}
		free(err);
		return rc;
	}
	tip = state_str(r, "tip");
	saved = state_str(r, "saved");
	/* not written yet says nothing, so it may be */
	dirty = !saved || strcmp(saved, "0");
	/*
	 * Your changes not saved yet (stopped before the snapshot) or put
	 * back already (stopped after the move was done): a reset would
	 * take them.
	 */
	untouched = dirty && !worktree_saved(r) && !rebase_in_progress(r);
	/*
	 * Done but for the last step, killed after your files were back:
	 * HEAD moved, and an edit or a drop still changes their lines.
	 */
	if (untouched && saved && !strcmp(saved, "1") && tip) {
		char *head = repo_rev(r, "HEAD"), *how = state_str(r, "how");

		if (head && strcmp(head, tip))
			lines_in_worktree(r, how, true);
		free(head);
		free(how);
	}

	if (!untouched &&
	    ((rebase_in_progress(r) && rebase_abort(r)) ||
	     (tip && git_quiet(r, "reset", "-q", "--hard", tip, NULL)) ||
	     (dirty && restore_worktree(r, true)))) {
		rc = rollback_failed(r, tip, true);
	} else {
		state_remove(r);
		sb_reset(&r->err);
		sb_adds(&r->err, err);
	}
	free(err);
	free(tip);
	free(saved);
	return rc;
}

/*
 * Whether the series now has fewer commits than the move's todo picked
 * (and the new commit it makes), one git.
 */
static bool commits_lost(struct repo *r, const char *how)
{
	struct strbuf todo = STRBUF_INIT, range = STRBUF_INIT;
	const char *p, *first = NULL;
	long picks = 0, now;
	char *count, *end;
	bool lost = false;

	if (state_read(r, "move-todo", &todo))
		goto out;
	for (p = sb_str(&todo); *p;
	     p = strchr(p, '\n') ? strchr(p, '\n') + 1 : p + strlen(p)) {
		if (strncmp(p, "pick ", 5))
			continue;
		if (!picks++)
			first = p + 5;
	}
	if (!first)
		goto out;
	sb_addf(&range, "%.*s^..HEAD", (int)strcspn(first, "\n"), first);
	count = git_line(r, "rev-list", "--count", range.buf, NULL);
	if (!count) {
		/* from the root commit on: all of HEAD */
		sb_reset(&r->err);
		count = git_line(r, "rev-list", "--count", "HEAD", NULL);
	}
	now = count ? strtol(count, &end, 10) : -1;
	lost = now >= 0 && now < picks + (how && !strcmp(how, "new"));
	free(count);
out:
	sb_release(&todo);
	sb_release(&range);
	return lost;
}

/* The rebase is done. Check the result, then put the work tree back. */
static int finish(struct repo *r)
{
	char *how = state_str(r, "how"), *expect = state_str(r, "expect"),
	     *conflicted = state_str(r, "conflicted"),
	     *saved = state_str(r, "saved"), *tree = NULL;
	char *tip = state_str(r, "tip"), *head = repo_rev(r, "HEAD");
	int rc = -1;

	tree = repo_rev(r, "HEAD^{tree}");
	if (expect && *expect && !conflicted && tree && strcmp(tree, expect)) {
		if (!roll_back(r))
			repo_err(r, "the result is not what the move should "
				    "make (the tip's tree differs); rolled "
				    "back");
		goto out;
	}
	/*
	 * HEAD at the old tip itself is a rebase aborted by hand: the series
	 * as it was, nothing to check
	 */
	if (conflicted && !(tip && head && !strcmp(tip, head)) &&
	    conflict_tree_ok(r, expect, "the series"))
		goto out;
	/*
	 * After a conflict a commit skipped or a reset of another program
	 * meanwhile can leave a commit out, and the tree is no proof then.
	 * Said, so that a commit gone is not gone unseen.
	 */
	if (conflicted && commits_lost(r, how))
		repo_warn(r,
			  "warning: the series has fewer commits than it had "
			  "(a commit was skipped or reset meanwhile); {undo} "
			  "takes the move back (old tip %.7s)\n",
			  tip ? tip : "?");
	if (saved && !strcmp(saved, "1")) {
		/*
		 * Your files exactly as they were, and the index as the
		 * new HEAD plus what you had staged. The old index has the
		 * old commits' lines.
		 */
		char *file = carve_path(r, "staged");
		struct strbuf staged = STRBUF_INIT;
		bool unfit;

		if (!access(file, F_OK) && state_read(r, "staged", &staged))
			repo_warn(r, "warning: what you had staged could not "
				     "be read, so it is unstaged now");
		free(file);
		/* after a stop you may have changed files: never over them */
		if (restore_worktree_restaged(r, &staged, conflicted, &unfit)) {
			/* still in progress, so that abort puts all back */
			sb_release(&staged);
			rc = repo_err(r, "the lines moved, but your files "
					 "could not be put back; they are "
					 "saved in " WT_REF);
			goto out;
		} else if (unfit) {
			repo_warn(r, "what you had staged is unstaged now (git "
				     "apply could not stage it on the new "
				     "commits)");
		}
		sb_release(&staged);
	} else if (how && !strcmp(how, "out") && tip) {
		/* the lines back in the work tree, unstaged */
		restore_files_from(r, tip, conflicted);
	}
	if (saved && !strcmp(saved, "1"))
		lines_in_worktree(r, how, false);
	state_remove(r);
	rc = 0;
out:
	free(how);
	free(expect);
	free(conflicted);
	free(saved);
	free(tree);
	free(tip);
	free(head);
	return rc;
}

/* Run the rebase on, doing a step at every break, until it is done or stops. */
static int run(struct repo *r)
{
	for (;;) {
		struct strbuf steps = STRBUF_INIT;
		char *n = NULL, *step = NULL;
		const char *p;
		long k, i;
		int rc;

		if (!rebase_in_progress(r))
			return finish(r);
		if (count_conflicts(r) > 0) {
			state_str_set(r, "conflicted", "1");
			repo_err(r,
				 "a later commit conflicts with the change: "
				 "resolve, stage, then {finish} to continue or "
				 "{abort} to give up");
			return 1;
		}
		if (!at_break(r)) {
			repo_err(r, "the rebase stopped (git status says why): "
				    "{finish} to continue, {abort} to give up");
			return 1;
		}
		state_read(r, "steps", &steps);
		n = state_str(r, "step");
		k = number_or(n, 0);
		free(n);
		/* the k-th line of steps */
		p = sb_str(&steps);
		for (i = 0; i < k && p; i++) {
			p = strchr(p, '\n');
			p = p ? p + 1 : NULL;
		}
		if (p && *p)
			step = xstrndup(p, strcspn(p, "\n"));
		sb_release(&steps);
		if (!step) {
			/* a break of the user's is not ours to do */
			rc = rebase_continue(r);
		} else {
			char num[32];

			snprintf(num, sizeof(num), "%ld", k + 1);
			state_str_set(r, "step", num);
			rc = do_step(r, step);
			free(step);
			if (rc)
				return rc;
			rc = rebase_continue(r);
		}
		if (rc < 0)
			return -1;
	}
}

/*
 * The todo picks every commit from base on, with a break after each commit
 * a step happens at, in order.
 */
/* Whether line l (len bytes) is id. */
static bool is_line(const char *id, const char *l, size_t len)
{
	return strlen(id) == len && !strncmp(id, l, len);
}

static int build_todo(struct repo *r, const char *base, const char *const *at,
		      const char *const *what, size_t n, struct strbuf *todo,
		      struct strbuf *steps)
{
	struct strbuf ids = STRBUF_INIT, range = STRBUF_INIT;
	const char *pos, *end, *l;
	size_t len, i;
	int rc = -1;

	if (base)
		sb_addf(&range, "%s..HEAD", base);
	else
		sb_adds(&range, "HEAD");
	if (list_commits(r, range.buf, &ids))
		goto out;
	pos = sb_str(&ids);
	end = pos + ids.len;
	while ((l = next_line(&pos, end, &len))) {
		const char *keep = NULL;

		for (i = 0; i < n; i++)
			if (is_line(at[i], l, len) && !strcmp(what[i], "keep"))
				keep = at[i];
		/* its tree as it was, as a pick would add its file again */
		if (keep)
			sb_addf(todo,
				"exec git read-tree -u -m HEAD %s^{tree} && "
				"git commit -q --allow-empty --no-verify -C "
				"%s\n",
				keep, keep);
		else
			sb_addf(todo, "pick %.*s\n", (int)len, l);
		for (i = 0; i < n; i++) {
			if (!is_line(at[i], l, len) || !strcmp(what[i], "keep"))
				continue;
			sb_adds(todo, "break\n");
			sb_addf(steps, "%s\n", what[i]);
		}
	}
	rc = 0;
out:
	sb_release(&ids);
	sb_release(&range);
	return rc;
}

/* Start the rebase with our todo (it stops at the first break). */
static int start_rebase(struct repo *r, const char *base, const char *todo)
{
	struct strbuf ed = STRBUF_INIT, e = STRBUF_INIT;
	char *file = carve_path(r, "move-todo");
	int rc;

	if (!todo || state_write(r, "move-todo", todo, strlen(todo))) {
		free(file);
		return -1;
	}
	/* git runs it as sh -c '<editor> "$@"': our todo over its own */
	sb_addf(&ed, "cp '%s'", file);
	/* a commit the lines leave empty goes, as without a rebase */
	rc = rebase_start(r, base, ed.buf, REBASE_DROP_EMPTY, &e);
	if (rc && !rebase_in_progress(r))
		rc = git_fail(r, "git rebase", &e);
	else
		rc = 0;
	sb_release(&ed);
	sb_release(&e);
	free(file);
	return rc;
}

/* Where commit is in HEAD's history, 0 for HEAD, 1 for HEAD^ and so on. */
static long depth_of(struct repo *r, const char *commit)
{
	struct strbuf range = STRBUF_INIT, ids = STRBUF_INIT;
	const char *p;
	long d = -1;

	/* the series checked already lists them, without git */
	sb_addf(&range, "%s..HEAD", commit);
	if (!list_commits(r, range.buf, &ids))
		for (d = 0, p = sb_str(&ids); (p = strchr(p, '\n')); p++)
			d++;
	sb_release(&range);
	sb_release(&ids);
	return d;
}

int commit_region(struct repo *r, const char *commit, const char *path,
		  const char *sel, struct region *rg, struct strbuf *blob)
{
	struct strbuf err = STRBUF_INIT, spec = STRBUF_INIT;
	struct fdiff *fd = NULL;
	const char *why;
	int rc = -1, n;

	if (load_commit_diff(r, commit, path, NULL, &fd))
		goto out;
	if (!fd) {
		repo_err(r, "%.7s does not change %s", commit, path);
		goto out;
	}
	if (!fdiff_line_ops(fd, &why)) {
		repo_err(r, "%s: %s", path, why);
		goto out;
	}
	n = sel_apply(fd, sel, &err);
	if (n < 0 || (!n && !err.len)) {
		repo_err(r, "%s", err.len ? err.buf : "nothing selected");
		goto out;
	}
	sb_addf(&spec, "%s:%s", commit, path);
	if (git_out(r, blob, "cat-file", "blob", spec.buf, NULL))
		goto out;
	/* the lines as the commit has them, the "staged" side of its diff */
	if (staged_region(fd, true, sb_str(blob), blob->len, rg, &err)) {
		repo_err(r, "%s", err.buf);
		goto out;
	}
	rc = 0;
out:
	if (fd) {
		fdiff_free(fd);
		free(fd);
	}
	sb_release(&err);
	sb_release(&spec);
	return rc;
}

/* The tree of commit, into hex. */
static int commit_tree(struct repo *r, const char *commit, char *hex,
		       size_t size)
{
	struct strbuf obj = STRBUF_INIT;
	char type[16];
	int rc = -1;

	if (!repo_cat(r, commit, &obj, type) && !strcmp(type, "commit") &&
	    mem_starts_with(sb_str(&obj), obj.len, "tree ")) {
		size_t n = strcspn(obj.buf + 5, "\n");

		if (n < size) {
			memcpy(hex, obj.buf + 5, n);
			hex[n] = '\0';
			rc = 0;
		}
	}
	if (rc)
		repo_err(r, "cannot read commit %s", commit);
	sb_release(&obj);
	return rc;
}

/*
 * The patch that makes path in commit into content (full blob ids), from
 * the commit's tree with the new blob in it, made by one git mktree.
 */
static int edit_patch(struct repo *r, const char *commit, const char *path,
		      const char *content, size_t len, struct strbuf *patch)
{
	struct strbuf blob = STRBUF_INIT, old = STRBUF_INIT, tree = STRBUF_INIT,
		      e = STRBUF_INIT;
	struct tree_builder b = TREE_BUILDER_INIT;
	struct tree_change ch = { 0 };
	struct argv a = ARGV_INIT;
	char ctree[65], mode[8];
	int rc = -1;
	bool found;

	if (git_in(r, content, len, &blob, "hash-object", "-w", "--no-filters",
		   "--stdin", NULL))
		goto out;
	sb_rtrim(&blob);
	if (commit_tree(r, commit, ctree, sizeof(ctree)) ||
	    tree_entry_of(r, ctree, path, mode, &old, &found))
		goto out;
	if (!found)
		snprintf(mode, sizeof(mode), "100644");
	ch.path = path;
	memcpy(ch.mode, mode, sizeof(ch.mode));
	ch.oid = blob.buf;
	if (tree_builder_start(r, &b) ||
	    tree_build(r, &b, ctree, &ch, 1, &tree))
		goto out;
	argv_push(&a, "--literal-pathspecs");
	push_diff_args(&a);
	argv_pushl(&a, "--binary", "--full-index", commit, tree.buf, "--", path,
		   NULL);
	if (run_git(&a, NULL, patch, &e)) {
		git_fail(r, "git diff", &e);
		goto out;
	}
	if (!patch->len) {
		repo_err(r, "nothing changed");
		goto out;
	}
	rc = 0;
out:
	tree_builder_end(&b);
	argv_clear(&a);
	sb_release(&blob);
	sb_release(&old);
	sb_release(&tree);
	sb_release(&e);
	return rc;
}

/*
 * The patches of the lines of m in commit, for each of its files joined:
 * commit_patch by dir into rem, or with add commit_patches into rem and
 * add. nlines, if not NULL, gets the changed lines of all of them.
 */
static int move_patches(struct repo *r, const char *commit, const char *name,
			const struct move_req *m, enum patch_dir dir,
			struct strbuf *rem, struct strbuf *add, int *nlines)
{
	struct line_sel one = { m->path, m->sel, NULL };
	const struct line_sel *v = m->nfiles ? m->files : &one;
	size_t n = m->nfiles ? m->nfiles : 1, i;
	int rc = 0, total = 0;

	for (i = 0; i < n && !rc; i++) {
		const char *sel = v[i].sel && *v[i].sel ? v[i].sel : NULL;
		struct strbuf r1 = STRBUF_INIT, a1 = STRBUF_INIT;
		int k = 0;

		rc = add ? commit_patches(r, commit, name, v[i].path, sel, &r1,
					  &a1) :
			   commit_patch(r, commit, name, v[i].path, sel, dir,
					&r1, &k);
		sb_add(rem, r1.buf ? r1.buf : "", r1.len);
		if (add)
			sb_add(add, a1.buf ? a1.buf : "", a1.len);
		total += k;
		sb_release(&r1);
		sb_release(&a1);
	}
	if (nlines)
		*nlines = total;
	return rc;
}

/*
 * HEAD itself needs no rebase for lines taken out or dropped or for a new
 * message, which also covers where a rebase of yours stopped. The commit
 * is made from a temporary index, since yours may hold other staged
 * changes, and then the lines leave your index too. The work tree keeps
 * them (out) or loses them.
 */
static int move_head(struct repo *r, const struct move_req *m, const char *head,
		     struct strbuf *msg)
{
	struct strbuf rem = STRBUF_INIT, envs = STRBUF_INIT, e = STRBUF_INIT;
	const char *env[] = { NULL, GIT_EDITOR_QUIET, NULL };
	char *idx = carve_path(r, "move-head-index");
	struct argv a = ARGV_INIT;
	struct run_opts o = { 0 };
	char name[8];
	int rc = -1;

	if (m->how == MOVE_REWORD) {
		argv_pushl(&a, "commit", "-q", "--amend", "--only", NULL);
		if (m->co && m->co->message)
			argv_pushl(&a, "-m", m->co->message, NULL);
		o.tty = r->tty && !(m->co && m->co->message);
		rc = run_git(&a, &o, NULL, o.tty ? NULL : &e);
		if (rc)
			git_fail(r, "git commit", &e);
		else if (msg)
			sb_addf(msg, "%.7s has its new message", head);
		goto out;
	}
	snprintf(name, sizeof(name), "%.7s", head);
	if (move_patches(r, head, name, m, PATCH_UNSTAGE, &rem, NULL, NULL))
		goto out;
	if (mkdir(r->carve_dir, 0777) && errno != EEXIST) {
		repo_err(r, "cannot create %s", r->carve_dir);
		goto out;
	}
	unlink(idx);
	sb_addf(&envs, "GIT_INDEX_FILE=%s", idx);
	env[0] = envs.buf;
	o.env = env;
	o.in = rem.buf;
	o.inlen = rem.len;
	argv_pushl(&a, "apply", "--cached", "--reverse", "--whitespace=nowarn",
		   "-", NULL);
	if (git_env(r, env, NULL, "read-tree", "HEAD", NULL) ||
	    run_git(&a, &o, NULL, &e)) {
		git_fail(r, "git apply", &e);
		goto out;
	}
	argv_clear(&a);
	{
		char *ptree = repo_rev(r, "HEAD^^{tree}");
		/*
		 * the temporary index's tree, when not all of HEAD's
		 * changes are gone
		 */
		struct strbuf t = STRBUF_INIT;
		bool all;

		sb_reset(&r->err);
		git_env(r, env, &t, "write-tree", NULL);
		sb_rtrim(&t);
		all = ptree && !strcmp(sb_str(&t), ptree);
		sb_release(&t);
		free(ptree);
		if (all) {
			repo_err(r,
				 "that is all HEAD changes: nothing would be "
				 "left of it");
			goto out;
		}
	}
	if (git_env(r, env, NULL, "commit", "-q", "--amend", "--no-edit",
		    "--no-verify", "--allow-empty", NULL))
		goto out;
	/* your index without the lines too, and the work tree as you choose */
	argv_pushl(&a, "apply", "--cached", "--reverse", "--whitespace=nowarn",
		   "-", NULL);
	o.env = NULL;
	if (run_git(&a, &o, NULL, NULL))
		repo_warn(r, "your index still has the lines (git apply could "
			     "not take them out there, your staged changes "
			     "may touch them)");
	argv_clear(&a);
	if (m->how == MOVE_DROP) {
		argv_pushl(&a, "apply", "--reverse", "--whitespace=nowarn", "-",
			   NULL);
		if (run_git(&a, &o, NULL, NULL))
			repo_warn(r, WT_KEPT_MSG);
	}
	if (msg)
		sb_addf(msg,
			m->how == MOVE_DROP ? "dropped from %.7s" :
					      TAKEN_OUT_MSG,
			head);
	rc = 0;
out:
	unlink(idx);
	free(idx);
	argv_clear(&a);
	sb_release(&rem);
	sb_release(&envs);
	sb_release(&e);
	return rc;
}

/*
 * A move in a rebase of yours, where it stopped. git cannot start a rebase
 * inside it, and the move runs in a worktree of its own, checked out at
 * HEAD with no rebase there. HEAD here then points at the result. Moving
 * lines between commits or into a new one keeps the tip's tree. That is
 * checked, and your rebase goes on from exactly the tree it stopped at.
 */
static int move_in_rebase(struct repo *r, const struct move_req *m,
			  const char *head, struct strbuf *msg)
{
	struct strbuf path = STRBUF_INIT, spec = STRBUF_INIT;
	char *now = NULL, *t0 = NULL, *t1 = NULL;
	struct repo w = { .tty = r->tty };
	int rc = -1;

	if (m->how != MOVE_INTO && m->how != MOVE_NEW && m->how != MOVE_REWORD)
		return repo_err(r, YOUR_REBASE_MSG);
	if (count_conflicts(r) > 0)
		return repo_err(r,
				"resolve the conflicts of your rebase first");
	if (r->carve_dir[0] != '/')
		sb_addf(&path, "%s/", r->top);
	sb_addf(&path, "%s", r->carve_dir);
	if (mkdir(path.buf, 0777) && errno != EEXIST) {
		repo_err(r, "cannot create %s: %s", path.buf, strerror(errno));
		goto out;
	}
	sb_adds(&path, "/rebase-move");
	/* remove one left by a crash first */
	git_quiet(r, "worktree", "remove", "--force", path.buf, NULL);
	git_quiet(r, "worktree", "prune", NULL);
	sb_reset(&r->err);
	if (git_quiet(r, "worktree", "add", "-q", "--detach", path.buf, head,
		      NULL))
		goto out;
	if (chdir(path.buf) || repo_open(&w)) {
		repo_err(r, "cannot use the worktree %s: %s", path.buf,
			 sb_str(&w.err));
		goto remove;
	}
	rc = move_lines(&w, m, msg);
	if (rc == 1) {
		move_abort(&w);
		rc = repo_err(r, "the move conflicts on its way to HEAD: "
				 "nothing changed; move the lines once your "
				 "rebase is done");
	} else if (rc) {
		repo_err(r, "%s", sb_str(&w.err));
	} else {
		now = repo_rev(&w, "HEAD");
	}
remove:
	if (chdir(r->top))
		rc = repo_err(r, "cannot chdir to %s: %s", r->top,
			      strerror(errno));
	if (!rc && now) {
		sb_addf(&spec, "%s^{tree}", head);
		t0 = repo_rev(r, spec.buf);
		sb_reset(&spec);
		sb_addf(&spec, "%s^{tree}", now);
		t1 = repo_rev(r, spec.buf);
		/*
		 * The move checks the tip itself. HEAD moves only if the
		 * check passed.
		 */
		if (!t0 || !t1 || strcmp(t0, t1))
			rc = repo_err(r, "the move would change the tree your "
					 "rebase stopped at: nothing changed");
		else if (git_quiet(r, "update-ref", "-m",
				   "git carve: move in "
				   "a rebase",
				   "--no-deref", "HEAD", now, head, NULL))
			rc = -1;
		else
			rc = rebase_amend_follow(r, head, now);
	} else if (!rc) {
		rc = repo_err(r, "the move left no HEAD");
	}
	git_quiet(r, "worktree", "remove", "--force", path.buf, NULL);
out:
	repo_release(&w);
	sb_release(&path);
	sb_release(&spec);
	free(now);
	free(t0);
	free(t1);
	return rc;
}

/*
 * The patches of a move by rebase into rem and add, from commit full.
 * later says the lines go in at the commit or after it, where the rest of
 * the commit is there. They then go in with the commit's new side around
 * them, which is the patch that takes them out, applied forward.
 */
static int rebase_patches(struct repo *r, const struct move_req *m,
			  const char *full, bool later, struct strbuf *rem,
			  struct strbuf *add)
{
	char name[8];

	if (m->how == MOVE_EDIT)
		return edit_patch(r, full, m->path, m->content, m->len, add);
	if (m->how == MOVE_REWORD)
		return 0;
	snprintf(name, sizeof(name), "%.7s", full);
	if (move_patches(r, full, name, m, PATCH_STAGE, rem, add, NULL))
		return -1;
	if (later) {
		sb_reset(add);
		sb_add(add, rem->buf ? rem->buf : "", rem->len);
	}
	return 0;
}

/* What a move of how did to full, into msg. */
static void say_done(enum move_how how, const char *full, struct strbuf *msg)
{
	if (!msg)
		return;
	switch (how) {
	case MOVE_OUT:
		sb_addf(msg, TAKEN_OUT_MSG, full);
		break;
	case MOVE_DROP:
		sb_addf(msg, "dropped from %.7s", full);
		break;
	case MOVE_INTO:
		sb_addf(msg, "moved from %.7s", full);
		break;
	case MOVE_NEW:
		sb_addf(msg, "moved from %.7s into a new commit", full);
		break;
	case MOVE_REWORD:
		sb_addf(msg, "%.7s has its new message", full);
		break;
	case MOVE_EDIT:
		sb_addf(msg, "%.7s has the lines as edited", full);
		break;
	}
}

/* What the message of a new commit of a move is made from. */
struct new_msg {
	const struct move_req *m;
	const char *dest; /* where the new commit goes after */
	const char *add;  /* the lines, as a patch of the new commit */
	const char *note; /* for its editor */
};

/*
 * The message of the new commit, as commit_step has git commit make it in
 * the rebase: the prefix from the history of the files it changes (not
 * those it adds), the sign-off and the note.
 */
static int new_message(struct repo *r, void *ctx, struct strbuf *out)
{
	const struct new_msg *x = ctx;
	struct commit_opts co = { 0 };
	const char **paths = NULL;
	struct fdiff *fds = NULL;
	size_t n = 0, np = 0, i;
	char *pfx = NULL;
	int rc;

	co.message = x->m->co ? x->m->co->message : NULL;
	co.signoff = config_signoff(r);
	co.note = x->note;
	if (!co.message &&
	    !diff_parse(x->add, strlen(x->add), &fds, &n, NULL)) {
		paths = xcalloc(n + 1, sizeof(*paths));
		for (i = 0; i < n; i++)
			if (!fds[i].is_new && fds[i].new_path)
				paths[np++] = fds[i].new_path;
		pfx = suggest_prefix_of(r, x->dest, paths, np);
	}
	rc = commit_message(r, &co, pfx, out);
	free(pfx);
	free(paths);
	fdiff_free_array(fds, n);
	return rc;
}

/*
 * Lines out of a commit or into another on trees, without the rebase,
 * where that does the same (movefast.h). Returns 1 when the rebase has to
 * do it.
 */
static int try_fast(struct repo *r, const struct move_req *m, const char *head,
		    const char *full, const char *dest, long dc, long dd,
		    const struct strbuf *rem, const struct strbuf *add,
		    const char *note)
{
	struct new_msg nm = { m, dest, sb_str(add), note };
	size_t n = m->nfiles ? m->nfiles : 1, i;
	struct move_fast f = { 0 };
	const char **paths;
	int rc;

	if (m->how == MOVE_REWORD)
		return reword_fast(r, head, full,
				   m->co ? m->co->message : NULL);
	f.message = m->message ? m->message : new_message;
	f.ctx = m->message ? m->ctx : &nm;
	f.editor = m->message ? m->editor : !(m->co && m->co->message);
	paths = xcalloc(n, sizeof(*paths));
	for (i = 0; i < n; i++)
		paths[i] = m->nfiles ? m->files[i].path : m->path;
	f.how = m->how;
	f.head = head;
	f.commit = full;
	f.dest = dest;
	f.dc = dc;
	f.dd = dd;
	f.rem = sb_str(rem);
	f.remlen = rem->len;
	f.add = sb_str(add);
	f.addlen = add->len;
	f.paths = paths;
	f.npaths = n;
	rc = move_fast(r, &f);
	free(paths);
	return rc;
}

/*
 * The general case is one rebase from the parent of the oldest commit
 * touched, with a break where each step is done. move_lines() takes the
 * ways without a rebase first, and try_fast before the rebase.
 */
/*
 * The commit m->dest of a move into it or after it, and its depth, or -1
 * with an error.
 */
static int dest_of(struct repo *r, const struct move_req *m, const char *full,
		   char **dest, long *dd)
{
	if (!m->dest || check_series_commit(r, m->dest, dest))
		return -1;
	*dd = depth_of(r, *dest);
	if (m->how == MOVE_INTO && !strcmp(*dest, full))
		return repo_err(r, "the lines are in %.7s already", full);
	return 0;
}

/*
 * What the editor of a new commit says, below the message: which lines,
 * the patch add, and from which commit.
 */
static void new_commit_note(struct repo *r, const char *full,
			    const struct strbuf *add, struct strbuf *note)
{
	char *subj = repo_commit_subject(r, full);

	sb_addf(note,
		"Lines moved out of %.7s \"%s\",\ninto this new commit:\n",
		full, subj ? subj : "");
	free(subj);
	commit_note_patch(note, sb_str(add));
}

/*
 * Into an older commit, lines that create a file there: the commit they
 * come from keeps its tree (the step "keep") instead of a pick, which
 * would add the file a second time. Returns the steps it added.
 */
static size_t keep_step(const char *full, const struct strbuf *add,
			const char **at, const char **what)
{
	if (!starts_with(sb_str(add), "new file mode ") &&
	    !strstr(sb_str(add), "\nnew file mode "))
		return 0;
	*at = full;
	*what = "keep";
	return 1;
}

/*
 * The steps of a move, at and what, in the order the rebase gets to them
 * (oldest first), older when dest is older than full. Returns how many.
 */
static size_t plan_steps(enum move_how how, const char *full, const char *dest,
			 bool older, const struct strbuf *add, const char **at,
			 const char **what)
{
	size_t nsteps = 0;

	if (how == MOVE_REWORD || how == MOVE_EDIT) {
		at[nsteps] = full;
		what[nsteps++] = how == MOVE_EDIT ? "amend-add" : "reword";
	} else if (how == MOVE_OUT || how == MOVE_DROP) {
		at[nsteps] = full;
		what[nsteps++] = "amend-remove";
	} else {
		const char *dstep = how == MOVE_INTO ? "amend-add" : "new";

		if (older) {
			/*
			 * When an older commit gets them, the commit they
			 * come from no longer adds them once it is picked
			 * again, and there is nothing to take out there.
			 */
			at[nsteps] = dest;
			what[nsteps++] = dstep;
			nsteps += keep_step(full, add, at + nsteps,
					    what + nsteps);
		} else {
			/* out here, into the commit there (or a new one) */
			at[nsteps] = full;
			what[nsteps++] = "amend-remove";
			at[nsteps] = dest;
			what[nsteps++] = dstep;
		}
	}
	return nsteps;
}

static int move_by_rebase(struct repo *r, const struct move_req *m,
			  const char *head, struct strbuf *msg)
{
	struct strbuf rem = STRBUF_INIT, add = STRBUF_INIT, todo = STRBUF_INIT,
		      steps = STRBUF_INIT, expect = STRBUF_INIT,
		      note = STRBUF_INIT;
	static const char *const hows[] = { "out", "drop",   "into",
					    "new", "reword", "edit" };
	char *full = NULL, *dest = NULL, *base = NULL;
	const char *at[2], *what[2];
	enum move_how how = m->how;
	bool dirty, staged;
	size_t nsteps = 0;
	long dc, dd = -1;
	int rc = -1;

	if ((size_t)how >= sizeof(hows) / sizeof(*hows)) {
		repo_err(r, "no such move");
		goto out;
	}
	if (check_series_commit(r, m->commit, &full))
		goto out;
	dc = depth_of(r, full);
	if ((how == MOVE_INTO || how == MOVE_NEW) &&
	    dest_of(r, m, full, &dest, &dd))
		goto out;
	/* the patches, checked before anything changes */
	if (rebase_patches(r, m, full, dd >= 0 && dd <= dc, &rem, &add))
		goto out;
	if (how == MOVE_NEW)
		new_commit_note(r, full, &add, &note);
	rc = try_fast(r, m, head, full, dest, dc, dd, &rem, &add,
		      note.len ? note.buf : NULL);
	if (rc > 0 && m->fast_only) {
		rc = 2;
		goto out;
	}
	if (rc <= 0) {
		if (!rc)
			say_done(how, full, msg);
		goto out;
	}
	rc = -1;
	nsteps = plan_steps(how, full, dest, dd > dc, &add, at, what);
	/* from the parent of the oldest commit touched */
	base = parent_of(r, (how == MOVE_INTO || how == MOVE_NEW) && dd > dc ?
				    dest :
				    full);
	if (build_todo(r, base, at, what, nsteps, &todo, &steps))
		goto out;
	dirty = !tree_is_clean_staged(r, &staged);
	if (state_str_set(r, "op", "move") || state_str_set(r, "tip", head) ||
	    state_str_set(r, "how", hows[how]) ||
	    state_write(r, "steps", steps.buf, steps.len) ||
	    state_str_set(r, "step", "0") ||
	    state_write(r, "remove", rem.buf, rem.len) ||
	    state_write(r, "add", add.buf, add.len) ||
	    state_str_set(r, "newmsg",
			  m->co && m->co->message ? m->co->message : "") ||
	    state_write(r, "newnote", note.buf, note.len) ||
	    state_str_set(r, "saved", dirty ? "1" : "0") ||
	    state_str_set(r, "target", full)) {
		state_remove(r);
		goto out;
	}
	/* what the tip must be after it, the same or without the lines */
	expected_tree(r, head, !staged,
		      how == MOVE_OUT || how == MOVE_DROP ? 1 :
		      how == MOVE_EDIT			  ? 2 :
							    0,
		      &expect);
	/*
	 * before the work tree is saved nothing was changed: only the state
	 * of this request goes, never a reset that would take your edits.
	 * What you staged is read now, as a git that fails at the end
	 * would leave it unstaged unseen.
	 */
	if (state_write(r, "expect", expect.buf, expect.len) ||
	    (dirty && staged && save_staged(r)) ||
	    (dirty && save_worktree(r) < 0)) {
		state_remove(r);
		r->untouched = true;
		rc = -1;
		goto out;
	}
	/* your changes out of the way, put back at the end */
	if (dirty && git_quiet(r, "reset", "-q", "--hard", NULL))
		goto fail;
	if (start_rebase(r, base, todo.buf))
		goto fail;
	rc = run(r);
	if (rc < 0 && move_in_progress(r)) {
		/* an error in a step leaves nothing half done behind */
		roll_back(r);
	}
	if (!rc)
		say_done(how, full, msg);
	goto out;
fail:
	roll_back(r);
	rc = -1;
out:
	free(full);
	free(dest);
	free(base);
	sb_release(&rem);
	sb_release(&add);
	sb_release(&todo);
	sb_release(&steps);
	sb_release(&note);
	sb_release(&expect);
	return rc;
}

/*
 * Lines of HEAD (sel of its diff of path, NULL for all of it) into a new
 * commit right before HEAD (before) or right after it, committed as co
 * says. Without a message the editor opens, and hooks run. HEAD keeps its
 * message and author, and the tip's tree does not change. On a failure
 * HEAD is restored.
 */
static int carve_head(struct repo *r, bool before, const struct move_req *m,
		      const struct commit_opts *co, struct strbuf *msg)
{
	char *head = NULL, *tree = NULL, *htree = NULL, *ptree = NULL;
	struct strbuf patch = STRBUF_INIT, what = STRBUF_INIT;
	struct strbuf note = STRBUF_INIT;
	struct commit_opts c2;
	int rc = -1, n = 0;

	if (op_in_progress(r))
		return repo_err(r, OP_BUSY_MSG);
	if (!tree_is_clean(r, NULL)) {
		refuse_dirty(r);
		goto out;
	}
	head = repo_rev(r, "HEAD");
	htree = repo_rev(r, "HEAD^{tree}");
	ptree = repo_rev(r, "HEAD^^{tree}");
	if (!head || !htree || !ptree) {
		repo_err(r, "HEAD has no parent to carve against");
		goto out;
	}
	if (move_patches(r, "HEAD", "the commit", m,
			 before ? PATCH_STAGE : PATCH_UNSTAGE, &patch, NULL,
			 &n))
		goto out;
	if (m->nfiles > 1)
		sb_addf(&what, "%d changed line%s of %zu files", n,
			n == 1 ? "" : "s", m->nfiles);
	else if (n)
		sb_addf(&what, "%d changed line%s of %s", n, n == 1 ? "" : "s",
			m->nfiles ? m->files[0].path : m->path);
	else
		sb_addf(&what, "%s", m->nfiles ? m->files[0].path : m->path);
	/* the editor says what this commit is, the lines and where from */
	{
		char *subj = repo_commit_subject(r, head);

		sb_addf(&note,
			"Lines carved out of %.7s \"%s\",\ninto this "
			"new commit %s it:\n",
			head, subj ? subj : "", before ? "before" : "after");
		free(subj);
		commit_note_patch(&note, sb_str(&patch));
		c2 = *co;
		c2.note = sb_str(&note);
	}
	git_status_of(r, "update-index", "-q", "--refresh", NULL);
	if (before) {
		/*
		 * The parent plus the lines, committed as a new commit,
		 * then the commit on top of it with its tree and message
		 * as they were. The work tree is the commit's all along.
		 */
		if (git_quiet(r, "reset", "-q", "--soft", "HEAD^", NULL) ||
		    git_quiet(r, "read-tree", "HEAD", NULL) ||
		    apply_patch(r, &patch, false))
			goto rollback;
		tree = git_line(r, "write-tree", NULL);
		if (!tree || !strcmp(tree, htree)) {
			repo_err(r, WHOLE_COMMIT_MSG);
			goto rollback;
		}
		if (carve_commit(r, &c2) ||
		    git_quiet(r, "read-tree", head, NULL) ||
		    git_env(r, git_quiet_editor, NULL, "commit", "-q", "-C",
			    head, NULL))
			goto rollback;
		sb_addf(msg, "carved %s into a new commit before it", what.buf);
	} else {
		/* out of the commit, then committed again on top of it */
		if (git_apply(r, &patch, APPLY_INDEX | APPLY_REVERSE))
			goto rollback;
		tree = git_line(r, "write-tree", NULL);
		if (!tree || !strcmp(tree, ptree)) {
			repo_err(r, WHOLE_COMMIT_MSG);
			goto rollback;
		}
		if (git_env(r, git_quiet_editor, NULL, "commit", "-q",
			    "--amend", "--no-edit", NULL) ||
		    git_apply(r, &patch, APPLY_INDEX) || carve_commit(r, &c2))
			goto rollback;
		sb_addf(msg, "carved %s into a new commit after it", what.buf);
	}
	{
		/* in your rebase, its edit stop follows HEAD */
		char *now = repo_rev(r, "HEAD");

		if (now)
			rebase_amend_follow(r, head, now);
		free(now);
	}
	rc = 0;
	goto out;
rollback:
	/* the tracked files were clean, and the commit is exactly as it was */
	if (git_quiet(r, "reset", "-q", "--hard", head, NULL))
		repo_warn(r, "could not restore %.12s: git reset --hard %s",
			  head, head);
	rc = -1;
out:
	sb_release(&patch);
	sb_release(&what);
	sb_release(&note);
	free(head);
	free(tree);
	free(htree);
	free(ptree);
	return rc;
}

int move_lines(struct repo *r, const struct move_req *m, struct strbuf *msg)
{
	char *full = NULL, *head = NULL;
	int rc = -1;

	/* lines out of HEAD, dropped or reworded, straight without a rebase */
	head = repo_rev(r, "HEAD");
	full = resolve_commit(r, m->commit);
	sb_reset(&r->err);
	/*
	 * The paths without check_series_commit: HEAD (a new commit before
	 * it leaves its parent as it is), and in your rebase the commit and
	 * where its lines go
	 */
	if (head && full && !strcmp(head, full) && publish_refuse_from(r, full))
		goto out;
	if (head && full && strcmp(head, full) && foreign_rebase(r) &&
	    (publish_refuse_from(r, full) ||
	     (m->dest && publish_refuse_from(r, m->dest))))
		goto out;
	if (head && full && !strcmp(head, full) &&
	    (m->how == MOVE_OUT || m->how == MOVE_DROP ||
	     m->how == MOVE_REWORD)) {
		if (move_in_progress(r) || count_conflicts(r) > 0) {
			repo_err(r, OP_BUSY_MSG);
			goto out;
		}
		rc = move_head(r, m, head, msg);
		if (!rc) {
			/* in your rebase, its edit stop follows HEAD */
			char *now = repo_rev(r, "HEAD");

			if (now)
				rc = rebase_amend_follow(r, head, now);
			free(now);
		}
		goto out;
	}
	if (head && full && !strcmp(head, full) && m->how == MOVE_NEW &&
	    m->dest) {
		/*
		 * a new commit right after HEAD, or right before it as a
		 * carve
		 */
		char *d = resolve_commit(r, m->dest);
		char *parent = parent_of(r, head);
		bool before;
		bool after;

		after = d && !strcmp(d, head);
		before = d && parent && !strcmp(d, parent);

		free(d);
		free(parent);
		sb_reset(&r->err);
		if (after || before) {
			struct commit_opts co = { 0 };

			if (m->co)
				co = *m->co;
			rc = carve_head(r, before, m, &co, msg);
			goto out;
		}
	}
	if (head && foreign_rebase(r)) {
		rc = move_in_rebase(r, m, head, msg);
		goto out;
	}
	rc = move_by_rebase(r, m, head, msg);
out:
	free(full);
	free(head);
	return rc;
}

int move_continue(struct repo *r)
{
	char *pending;
	int rc;

	if (!move_in_progress(r))
		return repo_err(r, "no move in progress");
	if (move_fast_pending(r)) {
		bool done;

		/* cut off: done when the branch moved, else undone */
		if (move_fast_recover(r, &done))
			return -1;
		return done ? 0 :
			      repo_err(r, "the move was cut off before the "
					  "branch moved; nothing changed");
	}
	if (count_conflicts(r) > 0)
		return repo_err(r,
				"resolve the conflicts and stage them first");
	pending = state_str(r, "pending");
	if (pending && *pending) {
		/* the step whose lines conflicted is resolved, commit it */
		rc = commit_step(r, pending);
		free(pending);
		if (rc)
			return -1;
		state_str_set(r, "pending", "");
		rc = rebase_continue(r);
		if (rc < 0)
			return -1;
	} else {
		free(pending);
		/* git commits a pick that conflicted and was resolved */
		if (rebase_in_progress(r) && !at_break(r)) {
			state_str_set(r, "conflicted", "1");
			if (rebase_continue(r) < 0)
				return -1;
		}
	}
	return run(r);
}

int move_abort(struct repo *r)
{
	if (!move_in_progress(r))
		return repo_err(r, "no move in progress");
	return roll_back(r);
}

int edit_commit_lines(struct repo *r, const char *commit, const char *path,
		      const char *sel, const char *text, size_t len,
		      struct strbuf *msg)
{
	struct strbuf blob = STRBUF_INIT, content = STRBUF_INIT;
	struct region rg = { 0, 0, STRBUF_INIT };
	struct move_req req = { 0 };
	int rc = -1;

	if (!commit_region(r, commit, path, sel, &rg, &blob)) {
		splice_lines(sb_str(&blob), blob.len, rg.start, rg.count, text,
			     len, &content);
		req.how = MOVE_EDIT;
		req.commit = commit;
		req.path = path;
		req.content = sb_str(&content);
		req.len = content.len;
		rc = move_lines(r, &req, msg);
	}
	region_release(&rg);
	sb_release(&blob);
	sb_release(&content);
	return rc;
}

char *commit_before(struct repo *r, const char *rev)
{
	struct strbuf spec = STRBUF_INIT;
	char *id;

	sb_addf(&spec, "%s^{commit}^", rev);
	id = repo_rev(r, spec.buf);
	sb_release(&spec);
	if (!id)
		repo_err(r, "%s has no commit before it", rev);
	return id;
}
