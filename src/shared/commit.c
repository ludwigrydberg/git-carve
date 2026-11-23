// SPDX-License-Identifier: MIT
#include "shared/commit.h"
#include "shared/message.h"
#include "shared/opstate.h"
#include "base/spawn.h"
#include "base/revs.h"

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
