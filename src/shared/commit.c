// SPDX-License-Identifier: MIT
#include "shared/commit.h"
#include "shared/publish.h"
#include "shared/message.h"
#include "shared/opstate.h"
#include "base/config.h"
#include "base/spawn.h"
#include "base/revs.h"
#include "base/catfile.h"
#include "base/testpoint.h"
#include "change/txn.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int commit_run(struct repo *r, const struct commit_opts *o, const char *file,
	       enum msg_mode mode)
{
	struct run_opts ro = { .tty = true };
	struct strbuf err = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	int rc;

	if (o->amend && !o->checked && publish_refuse_from(r, "HEAD"))
		return -1;
	if (mode == MSG_TEMPLATE || mode == MSG_EDIT_FILE) {
		/*
		 * Our templates keep their notes below a scissors line.
		 * Only that part goes, and a line of the message starting
		 * with the comment character (#define) stays.
		 */
		char cc[32];

		snprintf(cc, sizeof(cc), "core.commentChar=%c",
			 commit_comment_char(r));
		argv_pushl(&a, "-c", cc, "commit", "--cleanup=scissors", NULL);
	} else {
		argv_push(&a, "commit");
	}
	if (o->quiet)
		argv_push(&a, "-q");
	if (o->amend)
		argv_push(&a, "--amend");
	if (o->no_status)
		argv_push(&a, "--no-status");
	if (file && mode == MSG_TEMPLATE) {
		argv_pushl(&a, "-t", file, NULL);
		if (o->note && !o->no_status)
			argv_push(&a, "--no-status");
	} else if (file) {
		argv_pushl(&a, "-F", file, NULL);
		if (mode == MSG_EDIT_FILE)
			argv_push(&a, "-e");
	} else if (o->message) {
		argv_pushl(&a, "-m", o->message, NULL);
		if (mode == MSG_EDIT_FILE)
			argv_push(&a, "-e");
	} else if (o->signoff) {
		argv_push(&a, "-s");
	}
	rc = run_git(&a, &ro, NULL, &err);
	argv_clear(&a);
	if (rc) {
		repo_err(r, "git commit failed");
		repo_err_detail(r, &err);
	}
	sb_release(&err);
	return rc ? -1 : 0;
}

/* Whether msg has a scissors line of comment character cc. */
static bool has_scissors(const char *msg, char cc)
{
	struct strbuf cut = STRBUF_INIT;
	bool has;

	message_cut(msg, cc, &cut);
	has = cut.len < strlen(msg);
	sb_release(&cut);
	return has;
}

int commit_edit(struct repo *r, const char *text, bool scissors,
		struct strbuf *out)
{
	const char *path = repo_git_path(r, "COMMIT_EDITMSG");
	char cc = commit_comment_char(r);
	struct strbuf cut = STRBUF_INIT;
	struct strbuf t = STRBUF_INIT;
	int rc = -1;

	if (!path) {
		repo_err(r, "cannot find COMMIT_EDITMSG");
		goto out;
	}
	sb_adds(&t, text);
	sb_addch(&t, '\n');
	if (scissors) {
		if (!has_scissors(text, cc))
			add_scissors(&t, cc);
	} else {
		sb_addf(&t,
			"%c Please enter the commit message for your changes. "
			"Lines starting\n%c with '%c' will be ignored, and an "
			"empty message aborts the commit.\n",
			cc, cc, cc);
	}
	if (write_file(path, t.buf, t.len)) {
		repo_err(r, "cannot write %s", path);
		goto out;
	}
	if (run_editor(r, path, 0))
		goto out;
	sb_reset(&t);
	if (read_file(path, &t)) {
		repo_err(r, "cannot read %s", path);
		goto out;
	}
	if (scissors) {
		message_cut(sb_str(&t), cc, &cut);
		message_cleanup(sb_str(&cut), 0, out);
	} else {
		message_cleanup(sb_str(&t), cc, out);
	}
	rc = 0;
out:
	sb_release(&t);
	sb_release(&cut);
	return rc;
}

/*
 * The template of a new commit in the editor that starts from "prefix: ",
 * the subsystem the staged files' history uses, then the sign-off and the
 * note below a scissors line.
 */
static int new_template(struct repo *r, const struct commit_opts *o,
			const char *prefix, struct strbuf *t)
{
	char *line = NULL;

	if (prefix)
		sb_addf(t, "%s: \n", prefix);
	else
		sb_addch(t, '\n');
	if (o->signoff) {
		line = signoff_line(r);
		if (!line)
			return -1;
		sb_addf(t, "\n%s\n", line);
		free(line);
	}
	if (o->note) {
		char cc = commit_comment_char(r);
		const char *p = o->note;

		sb_addch(t, '\n');
		add_scissors(t, cc);
		while (*p) {
			size_t n = strcspn(p, "\n");

			if (n)
				sb_addf(t, "%c %.*s\n", cc, (int)n, p);
			else
				sb_addf(t, "%c\n", cc);
			p += n + (p[n] ? 1 : 0);
		}
	}
	return 0;
}

/*
 * A commit in the editor on new_template. Left unedited, git aborts as
 * usual.
 */
static int prefixed_commit(struct repo *r, const struct commit_opts *o,
			   const char *prefix)
{
	struct strbuf t = STRBUF_INIT;
	int rc = -1;
	char *path;

	if (new_template(r, o, prefix, &t) ||
	    state_write(r, "COMMIT_TEMPLATE", t.buf, t.len))
		goto out;
	path = carve_path(r, "COMMIT_TEMPLATE");
	rc = commit_run(r, o, path, MSG_TEMPLATE);
	unlink(path);
	free(path);
	/* the directory goes unless an operation keeps state in it */
	rmdir(r->carve_dir);
out:
	sb_release(&t);
	return rc;
}

int commit_message(struct repo *r, const struct commit_opts *o,
		   const char *prefix, struct strbuf *out)
{
	struct strbuf t = STRBUF_INIT, e = STRBUF_INIT, cut = STRBUF_INIT,
		      clean = STRBUF_INIT;
	char cc = commit_comment_char(r);
	char *line = NULL;
	int rc = -1;

	if (o->message) {
		/* git commit -m, cleaned up as git commit does it then */
		if (o->signoff) {
			if (add_signoff(r, o->message, &t))
				goto out;
		} else {
			sb_adds(&t, o->message);
		}
		message_cleanup(sb_str(&t), 0, out);
	} else if (prefix || o->note) {
		/* git commit -t with --cleanup=scissors */
		if (new_template(r, o, prefix, &t) ||
		    commit_edit(r, sb_str(&t), true, out))
			goto out;
		message_cut(sb_str(&t), cc, &cut);
		message_cleanup(sb_str(&cut), 0, &clean);
		if (!strcmp(sb_str(out), sb_str(&clean))) {
			repo_err(r, "you did not edit the message: nothing "
				    "done");
			goto out;
		}
	} else {
		/* git commit [-s] in the editor */
		if (o->signoff) {
			line = signoff_line(r);
			if (!line)
				goto out;
			sb_addf(&t, "\n\n%s\n", line);
		}
		if (commit_edit(r, sb_str(&t), false, out))
			goto out;
	}
	if (!out->len) {
		repo_err(r, EMPTY_MESSAGE);
		goto out;
	}
	rc = 0;
out:
	free(line);
	sb_release(&t);
	sb_release(&e);
	sb_release(&cut);
	sb_release(&clean);
	return rc;
}

int commit_plain(struct repo *r, const struct commit_opts *o)
{
	struct strbuf given = STRBUF_INIT, text = STRBUF_INIT;
	enum msg_mode mode = MSG_FILE;
	struct commit_opts so = *o;
	int rc = -1;

	if (!o->message && !o->file && !o->amend) {
		char *pfx = suggest_prefix(r);

		if (pfx || o->note) {
			rc = prefixed_commit(r, o, pfx);
			free(pfx);
			return rc;
		}
	}
	if (!o->signoff)
		return commit_run(r, o, o->file, MSG_FILE);
	if (o->message) {
		sb_adds(&given, o->message);
	} else if (o->file) {
		if (read_file(o->file, &given)) {
			repo_err(r, "cannot read %s", o->file);
			goto out;
		}
	} else if (o->amend) {
		/* the editor starts from HEAD's message, signed off */
		if (repo_commit_message(r, "HEAD", &given))
			goto out;
		mode = MSG_EDIT_FILE;
	} else {
		rc = commit_run(r, o, NULL, MSG_FILE); /* git commit -s */
		goto out;
	}
	if (add_signoff(r, sb_str(&given), &text))
		goto out;
	so.message = sb_str(&text);
	so.file = NULL;
	rc = commit_run(r, &so, NULL, mode);
out:
	sb_release(&given);
	sb_release(&text);
	return rc;
}

/* The refusal when another git moved HEAD before the amend. */
#define HEAD_MOVED_NOTHING_MSG "HEAD moved meanwhile: nothing done"

/* Whether the parents of commits a and b are the same. */
static bool same_parents(struct repo *r, const char *a, const char *b)
{
	struct strbuf oa = STRBUF_INIT, ob = STRBUF_INIT;
	struct argv pa = ARGV_INIT, pb = ARGV_INIT;
	bool same;
	size_t i;

	same = !repo_cat(r, a, &oa, NULL) && !repo_cat(r, b, &ob, NULL);
	commit_parents(sb_str(&oa), &pa);
	commit_parents(sb_str(&ob), &pb);
	same = same && pa.n == pb.n;
	for (i = 0; same && i < pa.n; i++)
		same = !strcmp(pa.v[i], pb.v[i]);
	argv_clear(&pa);
	argv_clear(&pb);
	sb_release(&oa);
	sb_release(&ob);
	return same;
}

/* HEAD moved from made back to to, or a warning. */
static void head_back(struct repo *r, const char *to, const char *made)
{
	struct strbuf keep = STRBUF_INIT;

	sb_add(&keep, sb_str(&r->err), r->err.len);
	if (git_quiet(r, "update-ref", "-m", "carve: amend taken back", "HEAD",
		      to, made, NULL))
		repo_warn(r, "warning: HEAD stays at the amended %.7s\n", made);
	sb_reset(&r->err);
	sb_add(&r->err, sb_str(&keep), keep.len);
	sb_release(&keep);
}

int commit_amend_owned(struct repo *r, const char *head,
		       int (*then)(struct repo *r, const char *made, void *ctx),
		       void *ctx, char **made)
{
	const struct strbuf *bound = repo_index_bound(r);
	char *now = NULL, *m = NULL, *expect;
	struct txn t = TXN_INIT;
	int rc = -1;

	*made = NULL;
	if (refuse_git_op(r) || publish_refuse_from(r, head))
		return -1;
	if (txn_begin(r, &t))
		return -1;
	if (bound && (t.start.data.len != bound->len ||
		      memcmp(t.start.data.buf, bound->buf, bound->len))) {
		repo_err(r, INDEX_CHANGED_MSG);
		goto abort;
	}
	test_point("fixup:amend");
	now = repo_rev(r, "HEAD");
	if (!now || strcmp(now, head)) {
		repo_err(r, HEAD_MOVED_NOTHING_MSG);
		/* what was staged may be in that commit now: it stays */
		repo_txn_unkeep(r);
		goto abort;
	}
	/* git's own amend (hooks, signing, notes), of the copy */
	if (git_env(r, git_quiet_editor, NULL, "commit", "-q", "--amend",
		    "--no-edit", NULL))
		goto abort;
	m = repo_rev(r, "HEAD");
	if (!m)
		goto abort;
	/*
	 * another git moved HEAD during the amend: HEAD may not be the
	 * commit made here, so it is not touched, only told (CONTRIBUTING,
	 * other writers)
	 */
	if (!same_parents(r, m, head)) {
		repo_err(r,
			 "HEAD moved while it was amended and is now %.7s, "
			 "which git carve leaves as it is: check it",
			 m);
		repo_txn_unkeep(r);
		goto abort;
	}
	/* the caller's step before the index is published (the split) */
	if (then && then(r, m, ctx)) {
		head_back(r, head, m);
		goto abort;
	}
	/*
	 * the tree and stamp of the index as published, with what a hook of
	 * the amend staged, for the undo entry: txn_expect asks for them
	 */
	expect = r->txn_expect;
	r->txn_expect = xstrdup("-");
	rc = txn_commit(r, &t);
	free(r->txn_expect);
	r->txn_expect = expect;
	if (rc) {
		head_back(r, head, m);
		goto out;
	}
	/* the undo entry holds this HEAD and index, not later ones */
	free(r->op_head);
	free(r->op_index);
	free(r->op_stamp);
	r->op_head = xstrdup(m);
	r->op_index = r->txn_after ? xstrdup(r->txn_after) : NULL;
	r->op_stamp = r->txn_after_stamp ? xstrdup(r->txn_after_stamp) : NULL;
	*made = m;
	m = NULL;
	goto out;
abort:
	txn_abort(r, &t);
out:
	free(now);
	free(m);
	return rc;
}
