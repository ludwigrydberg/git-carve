// SPDX-License-Identifier: MIT
/*
 * defer. The rebase stops at the commit, the lines go out of it, and a
 * new commit after it gets them.
 */
#include "ops/defer.h"
#include "ops/move.h"
#include "shared/commit.h"
#include "shared/message.h"
#include "ops/series.h"
#include "read/status.h"
#include "read/diff.h"
#include "change/patch.h"
#include "shared/opstate.h"
#include "shared/rebase.h"
#include "shared/treecheck.h"
#include "shared/cdiff.h"
#include "base/spawn.h"
#include "base/catfile.h"
#include "base/revs.h"
#include "read/selection.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/* The template of the new commit's message, made from target, into t. */
static void defer_template(struct repo *r, const char *target, struct strbuf *t)
{
	char *subject = series_subject(r, target);

	sb_addf(t, "\n\n# Split out of %.7s \"%s\".\n", target, subject);
	free(subject);
}

static int commit_new(struct repo *r, const char *target)
{
	struct run_opts o = { .tty = true };
	char *msg = state_str(r, "newmsg");
	struct strbuf tmpl = STRBUF_INIT;
	struct strbuf err = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	char *path = NULL;
	int rc;

	argv_pushl(&a, "commit", "-q", NULL);
	if (msg && *msg) {
		argv_pushl(&a, "-m", msg, NULL);
	} else {
		defer_template(r, target, &tmpl);
		state_write(r, "COMMIT_TEMPLATE", tmpl.buf, tmpl.len);
		path = carve_path(r, "COMMIT_TEMPLATE");
		argv_pushl(&a, "-t", path, NULL);
	}
	rc = run_git(&a, &o, NULL, &err);
	if (rc) {
		repo_err(r, "git commit failed");
		repo_err_detail(r, &err);
	}
	sb_release(&err);
	argv_clear(&a);
	free(msg);
	free(path);
	sb_release(&tmpl);
	return rc ? -1 : 0;
}

/*
 * After a conflict resolved by hand the series must still end in the tree
 * of tip, as a defer moves lines without changing what they add up to.
 */
static int same_content(struct repo *r, const char *tip)
{
	struct strbuf spec = STRBUF_INIT;
	char *want;
	int rc;

	sb_addf(&spec, "%s^{tree}", tip);
	want = repo_rev(r, spec.buf);
	rc = conflict_tree_ok(r, want, "the series");
	free(want);
	sb_release(&spec);
	return rc;
}

/* Continue the defer state machine until done or stopped. */
int defer_run(struct repo *r)
{
	struct strbuf patch = STRBUF_INIT, old = STRBUF_INIT,
		      range = STRBUF_INIT;
	char *phase, *target, *after, *tip, *conflicted;
	int rc = -1;

	for (;;) {
		phase = state_str(r, "phase");
		target = state_str(r, "target");
		after = state_str(r, "after");
		if (!phase || !target) {
			free(phase);
			free(target);
			free(after);
			return repo_err(r, "defer state is damaged");
		}
		if (!strcmp(phase, "apply")) {
			struct strbuf e = STRBUF_INIT;
			/* at the break after "after": bring the change back */
			struct argv a = ARGV_INIT;
			struct run_opts o = { 0 };

			sb_reset(&patch);
			state_read(r, "patch", &patch);
			o.in = patch.buf;
			o.inlen = patch.len;
			argv_pushl(&a, "apply", "--index", "--3way",
				   "--whitespace=nowarn", "-", NULL);
			rc = run_git(&a, &o, NULL, &e);
			argv_clear(&a);
			sb_release(&e);
			if (rc) {
				state_str_set(r, "phase", "commit");
				rc = rebase_stopped(
					r, "applying the deferred change");
				goto out;
			}
			state_str_set(r, "phase", "commit");
		} else if (!strcmp(phase, "commit")) {
			if (count_conflicts(r)) {
				rc = repo_err(r, "resolve and stage the "
						 "conflicted files first");
				goto out;
			}
			if (commit_new(r, target)) {
				repo_err(r, "committing the deferred change "
					    "failed; {finish} tries again, "
					    "{abort} gives up");
				goto out;
			}
			{
				char *nc = repo_rev(r, "HEAD");

				state_str_set(r, "newcommit", nc ? nc : "");
				free(nc);
			}
			state_str_set(r, "phase", "rebase");
			if (!after) {
				char *nt = repo_rev(r, "HEAD^{tree}");
				struct strbuf spec = STRBUF_INIT;
				char *ot;

				sb_addf(&spec, "%s^{tree}", target);
				ot = repo_rev(r, spec.buf);
				if (!nt || !ot || strcmp(nt, ot))
					repo_warn(r,
						  "warning: the new commit's "
						  "tree differs from %.7s",
						  target);
				free(nt);
				free(ot);
				sb_release(&spec);
			}
		} else if (!strcmp(phase, "rebase")) {
			char *newc = repo_rev(r, "HEAD");

			if (rebase_in_progress(r)) {
				rc = rebase_continue(r);
				if (rc < 0) {
					free(newc);
					goto out;
				}
				/* without a break of ours, it stopped */
				if (rc == 1 && (!after || count_conflicts(r))) {
					free(newc);
					rc = rebase_stopped(
						r, "replaying the series");
					goto out;
				}
				if (rc == 1 && after) {
					/* stopped at our break */
					sb_reset(&range);
					state_str_set(r, "phase", "apply");
					free(newc);
					free(phase);
					free(target);
					free(after);
					continue;
				}
			}
			/* done, and descendants must have kept their trees */
			tip = state_str(r, "tip");
			conflicted = state_str(r, "conflicted");
			sb_reset(&old);
			sb_reset(&range);
			rc = 0;
			if (tip && !conflicted) {
				const char *from = after ? after : target;
				int failed;

				sb_addf(&range, "%s..%s", from, tip);
				failed = list_commits(r, range.buf, &old);
				sb_reset(&range);
				/* commits above the new one */
				if (after) {
					char *nc = state_str(r, "newcommit");

					sb_addf(&range, "%s..HEAD",
						nc ? nc : newc);
					free(nc);
				} else {
					sb_addf(&range, "%s..HEAD", newc);
				}
				rc = check_replayed(
					r, failed ? NULL : sb_str(&old),
					range.buf);
			} else if (tip) {
				rc = same_content(r, tip);
			} /* which stops until you choose */
			if (!conflicted || !rc)
				state_remove(r);
			free(tip);
			free(conflicted);
			free(newc);
			goto out;
		} else {
			rc = repo_err(r, "unknown defer phase '%s'", phase);
			goto out;
		}
		free(phase);
		free(target);
		free(after);
	}
out:
	free(phase);
	free(target);
	free(after);
	sb_release(&patch);
	sb_release(&old);
	sb_release(&range);
	return rc;
}

/* What the message of the deferred commit is made from. */
struct defer_msg {
	const char *msg; /* given, or NULL or empty for the editor */
	const char *target;
};

/*
 * The deferred commit's message as commit_new has git commit make it: msg
 * cleaned up as with git commit -m, or the editor on the template. The
 * template is comments only, so left as it was it is an empty message.
 */
static int defer_message(struct repo *r, void *ctx, struct strbuf *out)
{
	const struct defer_msg *x = ctx;
	struct strbuf t = STRBUF_INIT;
	int rc = -1;

	if (x->msg && *x->msg) {
		message_cleanup(x->msg, 0, out);
	} else {
		defer_template(r, x->target, &t);
		if (commit_edit(r, sb_str(&t), false, out))
			goto out;
	}
	if (!out->len) {
		repo_err(r, EMPTY_MESSAGE);
		goto out;
	}
	rc = 0;
out:
	sb_release(&t);
	return rc;
}

/*
 * The defer without a rebase, as a move of the lines into a new commit
 * right after the commit, or after after (move_lines). Nothing in the
 * index or the work tree changes. Returns as move_lines with fast_only.
 */
static int defer_fast(struct repo *r, const char *full, const char *path,
		      const char *spec, const char *after, const char *msg)
{
	struct defer_msg x = { msg, full };
	struct strbuf said = STRBUF_INIT;
	struct move_req m = { 0 };
	int rc;

	m.how = MOVE_NEW;
	m.commit = full;
	m.path = path;
	m.sel = spec;
	m.dest = after ? after : full;
	m.message = defer_message;
	m.ctx = &x;
	m.editor = !(msg && *msg);
	m.fast_only = true;
	rc = move_lines(r, &m, &said);
	sb_release(&said);
	return rc;
}

/* The commit after, which must be newer than full, or NULL with an error. */
static char *after_commit_of(struct repo *r, const char *full,
			     const char *after)
{
	struct strbuf range = STRBUF_INIT, out = STRBUF_INIT;
	char *aft = resolve_commit(r, after);

	if (aft) {
		sb_addf(&range, "%s..HEAD", full);
		list_commits(r, range.buf, &out);
	}
	if (!aft || !strstr(sb_str(&out), aft)) {
		repo_err(r, "%s is not a commit between %.7s and HEAD", after,
			 full);
		free(aft);
		aft = NULL;
	}
	sb_release(&range);
	sb_release(&out);
	return aft;
}

int defer_lines(struct repo *r, const char *commit, const char *path,
		const char *spec, const char *after, const char *msg)
{
	char *full = NULL, *head = NULL, *aft = NULL, *ptree = NULL,
	     *itree = NULL, *ctree = NULL, *parent = NULL;
	struct strbuf err = STRBUF_INIT, patch = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	struct fdiff *fd = NULL;
	int rc = -1;

	if (check_series_commit(r, commit, &full))
		return -1;
	head = repo_rev(r, "HEAD");
	if (!head) {
		repo_err(r, "cannot read HEAD");
		goto out;
	}
	if (after && !(aft = after_commit_of(r, full, after)))
		goto out;
	/* HEAD is amended without a rebase below */
	if (strcmp(head, full)) {
		rc = defer_fast(r, full, path, spec, aft, msg);
		if (rc != 2)
			goto out;
		rc = -1;
	}
	if (!tree_is_clean(r, NULL)) {
		refuse_dirty(r);
		goto out;
	}
	/* validate the selection before touching anything */
	if (load_commit_diff(r, full, path, NULL, &fd))
		goto out;
	if (!fd) {
		repo_err(r, "%.7s does not change %s", full, path);
		goto out;
	}
	if (sel_apply(fd, spec, &err) <= 0) {
		repo_err(r, "%s", err.len ? err.buf : "nothing selected");
		goto out;
	}
	if (!fdiff_line_ops(fd, NULL)) {
		const char *why;

		fdiff_line_ops(fd, &why);
		repo_err(r, "%s: %s", path, why);
		goto out;
	}
	if (state_str_set(r, "op", "defer") || state_str_set(r, "tip", head) ||
	    state_str_set(r, "target", full) ||
	    state_str_set(r, "newmsg", msg ? msg : "") ||
	    (aft && state_str_set(r, "after", aft))) {
		state_remove(r);
		goto out;
	}
	if (strcmp(head, full) && rebase_edit_at(r, full, aft)) {
		state_remove(r);
		goto out;
	}

	/* at the target, take the selection out of it */
	if (apply_selection(r, fd, PATCH_UNSTAGE))
		goto abort;
	parent = parent_of(r, full);
	ptree = parent ? repo_rev(r, "HEAD~1^{tree}") :
			 xstrdup(repo_empty_tree(r));
	itree = git_line(r, "write-tree", NULL);
	ctree = repo_rev(r, "HEAD^{tree}");
	/*
	 * such as a last line without a newline paired with the same line
	 * that gets one for a line added after it
	 */
	if (ctree && itree && !strcmp(ctree, itree)) {
		repo_err(r,
			 "taking the selection out changes nothing in %.7s; "
			 "nothing to defer",
			 full);
		goto abort;
	}
	if (ptree && itree && !strcmp(ptree, itree)) {
		repo_err(r,
			 "the selection is all of %.7s; nothing would be "
			 "left of it",
			 full);
		goto abort;
	}
	if (git_quiet(r, "commit", "-q", "--amend", "--no-edit", NULL))
		goto abort;
	if (!aft) {
		if (git_quiet(r, "--literal-pathspecs", "add", "-A", "--", path,
			      NULL))
			goto abort;
		state_str_set(r, "phase", "commit");
	} else {
		/* carry the change to the break after "after" */
		argv_push(&a, "--literal-pathspecs");
		push_diff_args(&a);
		argv_pushl(&a, "--binary", "HEAD", "--", path, NULL);
		if (run_git(&a, NULL, &patch, NULL) ||
		    state_write(r, "patch", patch.buf, patch.len) ||
		    git_quiet(r, "reset", "-q", "--hard", "HEAD", NULL))
			goto abort;
		state_str_set(r, "phase", "rebase");
	}
	rc = defer_run(r);
	goto out;
abort:
	/* series_abort does the same for a defer, if this fails */
	if (rebase_in_progress(r) ?
		    rebase_abort(r) :
		    git_quiet(r, "reset", "-q", "--hard", head, NULL))
		rollback_failed(r, head, true);
	else
		state_remove(r);
	rc = -1;
out:
	fdiff_free(fd);
	free(fd);
	free(full);
	free(head);
	free(aft);
	free(ptree);
	free(itree);
	free(ctree);
	free(parent);
	argv_clear(&a);
	sb_release(&err);
	sb_release(&patch);
	return rc;
}
