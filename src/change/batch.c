// SPDX-License-Identifier: MIT
/* The lines of several files staged or unstaged together, all or none. */
#include "change/batch.h"
#include "change/txn.h"

static int one(struct repo *r, const struct line_sel *s, enum patch_dir dir)
{
	const char *p[1] = { s->path };

	if (s->sel && *s->sel)
		return stage_lines(r, s->path, s->sel, dir, s->expect);
	return dir == PATCH_STAGE ? stage_files(r, p, 1) :
				    unstage_files(r, p, 1);
}

int stage_batch(struct repo *r, const struct line_sel *v, size_t n,
		enum patch_dir dir)
{
	struct txn t = TXN_INIT;
	int rc = 0;
	size_t i;

	/*
	 * Every step on a private copy of the index, also for one file
	 * (a rename is staged before its lines): what another git staged
	 * meanwhile is never lost, and a step that fails leaves nothing.
	 */
	if (txn_begin(r, &t)) {
		r->untouched = true;
		return -1;
	}
	for (i = 0; i < n && !rc; i++)
		rc = one(r, &v[i], dir);
	if (rc) {
		txn_abort(r, &t);
		return -1;
	}
	return txn_commit(r, &t) ? -1 : 0;
}
