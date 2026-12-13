// SPDX-License-Identifier: MIT
/*
 * The tree after a conflict resolved by hand, against the one the
 * operation makes. A difference, or a tree that cannot be known, stops
 * the operation until the user gives it up or keeps the result.
 */
#include "shared/treecheck.h"
#include "base/catfile.h"
#include "shared/opstate.h"
#include "shared/rebase.h"

#include <stdlib.h>
#include <string.h>

/* At most this many paths of the difference in the one line of the error. */
#define SHOWN_PATHS 3

/* "a.c, b.c and 4 more files" from git diff --name-only, in out. */
static void name_paths(const char *list, struct strbuf *out)
{
	const char *p = list;
	size_t n = 0, len;

	while (*p) {
		len = strcspn(p, "\n");
		if (len && n < SHOWN_PATHS)
			sb_addf(out, "%s%.*s", n ? ", " : "", (int)len, p);
		n += len > 0;
		p += len + (p[len] == '\n');
	}
	if (n > SHOWN_PATHS)
		sb_addf(out, " and %zu more files", n - SHOWN_PATHS);
	/* git names a change of mode too: none is a diff that failed */
	if (!n)
		sb_adds(out, "files git could not list");
}

/* Whether state name holds head. */
static bool state_is(struct repo *r, const char *name, const char *head)
{
	char *k = state_str(r, name);
	bool yes = k && head && !strcmp(k, head);

	free(k);
	return yes;
}

/* Whether the user chose to keep head as it is ({keep}). */
static bool keeps_head(struct repo *r, const char *head)
{
	return state_is(r, "kept", head);
}

/* head waits for the user to keep it, with question q for a frontend. */
static int wait_for_keep(struct repo *r, const char *head, const char *q)
{
	if (state_str_set(r, "keep-head", head) ||
	    state_str_set(r, "keep-ask", q) ||
	    state_str_set(r, "rollback", "1"))
		return -1;
	return 0;
}

char *keep_question(struct repo *r)
{
	char *head = repo_rev(r, "HEAD"), *q = NULL;

	if (state_is(r, "keep-head", head))
		q = state_str(r, "keep-ask");
	free(head);
	return q;
}

int keep_result(struct repo *r)
{
	char *head = repo_rev(r, "HEAD");
	int rc = -1;

	if (!state_is(r, "keep-head", head))
		repo_err(r, "nothing waits to be kept");
	else if (state_str_set(r, "kept", head))
		repo_err(r, "cannot keep the result");
	else
		rc = 0;
	free(head);
	return rc;
}

int conflict_tree_ok(struct repo *r, const char *want, const char *what)
{
	struct strbuf files = STRBUF_INIT, names = STRBUF_INIT, q = STRBUF_INIT;
	char *head = repo_rev(r, "HEAD"), *now = repo_rev(r, "HEAD^{tree}");
	struct strbuf why = STRBUF_INIT;
	int rc = 0;

	if (!head || !now) {
		rc = repo_err(r, "cannot read HEAD to check %s", what);
		goto out;
	}
	if (want && *want && !strcmp(want, now))
		goto out;
	if (keeps_head(r, head)) {
		repo_warn(r,
			  "warning: kept as you chose: the series ends in "
			  "another tree than %s makes, or one not known",
			  what);
		goto out;
	}
	/* not known: only you can tell, as for a tree that differs */
	if (!want || !*want) {
		sb_addf(&q,
			"keep HEAD as you resolved it, though git carve "
			"cannot tell the tree %s should make?",
			what);
		sb_addf(&why,
			"git carve cannot tell the tree %s should make: check "
			"HEAD",
			what);
	} else {
		git_out(r, &files, "diff", "--name-only", "--no-renames", want,
			now, NULL);
		sb_reset(&r->err);
		name_paths(sb_str(&files), &names);
		sb_addf(&q,
			"keep HEAD as you resolved it, though %s differs from "
			"what it should make in %s?",
			what, names.buf);
		sb_addf(&why,
			"%s differs from what it should make in %s (git diff "
			"%s HEAD shows how)",
			what, names.buf, want);
	}
	/* abort puts back the series before it (see series_abort) */
	if (wait_for_keep(r, head, q.buf)) {
		rc = repo_err(r, "cannot keep the state of %s", what);
		goto out;
	}
	rc = repo_err(r,
		      "after your conflict resolution %s. {abort} goes back "
		      "to the series before it, {keep} keeps it",
		      why.buf);
out:
	sb_release(&files);
	sb_release(&names);
	sb_release(&q);
	sb_release(&why);
	free(head);
	free(now);
	return rc;
}

int replay_ok(struct repo *r, const char *old_ids, const char *range)
{
	char *head = repo_rev(r, "HEAD");
	int rc = 0;

	if (head && keeps_head(r, head)) {
		repo_warn(r, "warning: kept as you chose: the replayed "
			     "commits differ from the ones before");
		goto out;
	}
	rc = check_replayed(r, old_ids, range);
	if (!rc)
		goto out;
	/*
	 * not checked is no difference to keep: only a check again, and
	 * abort still goes back
	 */
	if (rc > 0) {
		rc = -1;
		if (state_str_set(r, "keep-head", "") ||
		    state_str_set(r, "rollback", "1"))
			goto out;
		sb_adds(&r->err, ". {finish} checks again, {abort} goes back "
				 "to the series before it");
		goto out;
	}
	if (!head || wait_for_keep(r, head,
				   "keep HEAD, though the replayed commits "
				   "differ from the ones before?"))
		goto out;
	sb_adds(&r->err, ". {abort} goes back to the series before it, "
			 "{keep} keeps it");
out:
	free(head);
	return rc;
}
