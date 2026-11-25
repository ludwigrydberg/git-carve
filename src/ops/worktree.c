// SPDX-License-Identifier: MIT
/* Changes of the work tree that a split in progress must know of. */
#include "ops/worktree.h"
#include "change/patch.h"
#include "ops/split.h"
#include "ops/undo.h"
#include "change/conflict.h"
#include "change/subst.h"
#include "read/diffload.h"

#include <errno.h>
#include <stdlib.h>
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

	if (undo_conflict_begin(r, &ub, path))
		return -1;
	rc = resolve_conflict(r, path, n, theirs);
	undo_conflict_end(r, &ub, path);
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
