// SPDX-License-Identifier: MIT
/* The lines of several files staged or unstaged together, all or none. */
#include "change/batch.h"
#include "change/snapshot.h"
#include "base/testpoint.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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
	struct index_copy start = INDEX_COPY_INIT, done = INDEX_COPY_INIT;
	char *before = NULL, *priv = NULL;
	const char *env;
	int rc = 0;
	size_t i;

	if (n == 1) {
		/* one git apply (or add), which changes all or nothing */
		rc = one(r, &v[0], dir);
		r->untouched = rc != 0;
		return rc ? -1 : 0;
	}
	/*
	 * Every step on a private copy of the index, which becomes the index
	 * only when all of them went through and nobody wrote the index
	 * meanwhile: what another git staged is never lost.
	 */
	priv = carve_path(r, "batch-index");
	if (!priv || index_save(r, &start)) {
		rc = -1;
		goto out;
	}
	if ((mkdir(r->carve_dir, 0777) && errno != EEXIST) ||
	    (start.exists &&
	     write_file(priv, start.data.buf, start.data.len))) {
		rc = repo_err(r, "cannot copy the index to %s: %s", priv,
			      strerror(errno));
		goto out;
	}
	/* prefetched gits read the real index */
	repo_prefetch_drop(r);
	env = getenv("GIT_INDEX_FILE");
	before = env ? xstrdup(env) : NULL;
	setenv("GIT_INDEX_FILE", priv, 1);
	for (i = 0; i < n && !rc; i++)
		rc = one(r, &v[i], dir);
	if (before)
		setenv("GIT_INDEX_FILE", before, 1);
	else
		unsetenv("GIT_INDEX_FILE");
	done.exists = true;
	if (!rc && read_file(priv, &done.data))
		rc = repo_err(r, "cannot read the copy of the index");
	test_point("batch:publish");
	if (!rc)
		rc = index_publish(r, &done, &start);
out:
	if (rc)
		r->untouched = true;
	if (priv)
		unlink(priv);
	free(priv);
	free(before);
	index_copy_release(&start);
	index_copy_release(&done);
	return rc ? -1 : 0;
}
