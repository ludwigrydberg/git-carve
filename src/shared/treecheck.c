// SPDX-License-Identifier: MIT
/*
 * The tree after a conflict resolved by hand, against the one the
 * operation makes. A difference stops the operation until the user
 * gives it up or keeps the result.
 */
#include "shared/treecheck.h"
#include "base/catfile.h"
#include "shared/opstate.h"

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
	if (!n)
		sb_adds(out, "the modes of files");
}

int conflict_tree_ok(struct repo *r, const char *want, const char *what)
{
	char *head = repo_rev(r, "HEAD"), *now = repo_rev(r, "HEAD^{tree}");
	struct strbuf files = STRBUF_INIT, names = STRBUF_INIT;
	char *kept = state_str(r, "keep-head");
	int rc = 0;

	if (!want || !*want)
		goto out;
	if (!head || !now) {
		rc = repo_err(r, "cannot read HEAD to check %s", what);
		goto out;
	}
	if (!strcmp(want, now))
		goto out;
	if (kept && !strcmp(kept, head)) {
		repo_warn(r,
			  "warning: kept as you chose: the series ends in "
			  "another tree than %s makes",
			  what);
		goto out;
	}
	/* abort puts back the series before it (see series_abort) */
	if (state_str_set(r, "keep-head", head) ||
	    state_str_set(r, "rollback", "1")) {
		rc = repo_err(r, "cannot keep the state of %s", what);
		goto out;
	}
	git_out(r, &files, "diff", "--name-only", "--no-renames", want, now,
		NULL);
	sb_reset(&r->err);
	name_paths(sb_str(&files), &names);
	rc = repo_err(r,
		      "after your conflict resolution %s differs from what "
		      "it should make in %s. {abort} goes back to the series "
		      "before it, {finish} again keeps it",
		      what, names.buf);
out:
	sb_release(&files);
	sb_release(&names);
	free(head);
	free(now);
	free(kept);
	return rc;
}
