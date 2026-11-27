// SPDX-License-Identifier: MIT
#include "shared/commit.h"
#include "shared/message.h"
#include "shared/opstate.h"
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

/*
 * A commit in the editor that starts from "prefix: ", the subsystem the
 * staged files' history uses. Left unedited, git aborts as usual.
 */
static int prefixed_commit(struct repo *r, const struct commit_opts *o,
			   const char *prefix)
{
	struct strbuf t = STRBUF_INIT;
	char *path, *line = NULL;
	int rc = -1;

	if (prefix)
		sb_addf(&t, "%s: \n", prefix);
	else
		sb_addch(&t, '\n');
	if (o->signoff) {
		line = signoff_line(r);
		if (!line)
			goto out;
		sb_addf(&t, "\n%s\n", line);
	}
	if (o->note) {
		char cc = commit_comment_char(r);
		const char *p = o->note;

		sb_addch(&t, '\n');
		add_scissors(&t, cc);
		while (*p) {
			size_t n = strcspn(p, "\n");

			if (n)
				sb_addf(&t, "%c %.*s\n", cc, (int)n, p);
			else
				sb_addf(&t, "%c\n", cc);
			p += n + (p[n] ? 1 : 0);
		}
	}
	if (state_write(r, "COMMIT_TEMPLATE", t.buf, t.len))
		goto out;
	path = carve_path(r, "COMMIT_TEMPLATE");
	rc = commit_run(r, o, path, MSG_TEMPLATE);
	unlink(path);
	free(path);
	/* the directory goes unless an operation keeps state in it */
	rmdir(r->carve_dir);
out:
	free(line);
	sb_release(&t);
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

/*
 * "name <email>" and "<time> <zone>" of the author line of a commit
 * object into the GIT_AUTHOR_* entries of env (three strbufs).
 */
static int author_env(const char *obj, struct strbuf *env)
{
	const char *a = strstr(obj, "\nauthor "), *lt, *gt, *eol;

	if (!a)
		return -1;
	a += 8;
	eol = strchr(a, '\n');
	lt = strchr(a, '<');
	gt = lt ? strchr(lt, '>') : NULL;
	if (!eol || !lt || !gt || gt > eol || lt == a)
		return -1;
	sb_addf(&env[0], "GIT_AUTHOR_NAME=%.*s", (int)(lt - a - 1), a);
	sb_addf(&env[1], "GIT_AUTHOR_EMAIL=%.*s", (int)(gt - lt - 1), lt + 1);
	sb_addf(&env[2], "GIT_AUTHOR_DATE=@%.*s", (int)(eol - gt - 2), gt + 2);
	return 0;
}

int commit_amend_owned(struct repo *r, const char *head, char **made)
{
	struct strbuf obj = STRBUF_INIT, out = STRBUF_INIT, tree = STRBUF_INIT,
		      env[3] = { STRBUF_INIT, STRBUF_INIT, STRBUF_INIT };
	const char *e[4] = { NULL, NULL, NULL, NULL }, *p, *msg;
	struct run_opts o = { 0 };
	struct argv a = ARGV_INIT;
	struct txn t = TXN_INIT;
	int rc = -1, i;

	*made = NULL;
	if (txn_begin(r, &t))
		return -1;
	/* exactly what the caller's staging published, when it was one */
	if (r->txn_keep &&
	    (t.start.data.len != r->txn_made.len ||
	     memcmp(t.start.data.buf, r->txn_made.buf, r->txn_made.len))) {
		txn_abort(r, &t);
		return repo_err(r, INDEX_CHANGED_MSG);
	}
	if (git_out(r, &tree, "write-tree", NULL) ||
	    repo_cat(r, head, &obj, NULL) || author_env(sb_str(&obj), env)) {
		repo_err(r, "cannot amend %.7s", head);
		goto abort;
	}
	sb_rtrim(&tree);
	/* the parents, the author and the message of head, a new tree */
	argv_pushl(&a, "commit-tree", sb_str(&tree), NULL);
	for (p = sb_str(&obj); (p = strstr(p, "\nparent ")); p += 8) {
		char *id = xstrndup(p + 8, strcspn(p + 8, "\n"));

		argv_pushl(&a, "-p", id, NULL);
		free(id);
	}
	msg = strstr(sb_str(&obj), "\n\n");
	msg = msg ? msg + 2 : "";
	for (i = 0; i < 3; i++)
		e[i] = env[i].buf;
	o.env = e;
	o.in = msg;
	o.inlen = strlen(msg);
	if (run_git(&a, &o, &out, NULL)) {
		repo_err(r, "git commit-tree failed");
		goto abort;
	}
	sb_rtrim(&out);
	test_point("fixup:amend");
	/* HEAD moves from head only: another git's commit since stays */
	if (git_quiet(r, "update-ref", "-m", "carve: amend", "HEAD",
		      sb_str(&out), head, NULL)) {
		repo_err(r, "HEAD moved meanwhile: nothing done");
		goto abort;
	}
	if (txn_commit(r, &t)) {
		struct strbuf keep = STRBUF_INIT;

		/* HEAD back, only from the commit made here */
		sb_add(&keep, sb_str(&r->err), r->err.len);
		if (git_quiet(r, "update-ref", "-m", "carve: amend taken back",
			      "HEAD", head, sb_str(&out), NULL))
			repo_warn(r,
				  "warning: HEAD stays at the amended %.7s\n",
				  sb_str(&out));
		sb_reset(&r->err);
		sb_add(&r->err, sb_str(&keep), keep.len);
		sb_release(&keep);
		goto out;
	}
	*made = sb_detach(&out);
	/* the undo entry holds this HEAD, not one another git made since */
	free(r->op_head);
	r->op_head = xstrdup(*made);
	rc = 0;
	goto out;
abort:
	txn_abort(r, &t);
out:
	argv_clear(&a);
	for (i = 0; i < 3; i++)
		sb_release(&env[i]);
	sb_release(&obj);
	sb_release(&out);
	sb_release(&tree);
	return rc;
}
