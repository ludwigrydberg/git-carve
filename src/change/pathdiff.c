// SPDX-License-Identifier: MIT
/* The diff of a path as the line operations see it, renames and copies. */
#include "change/pathdiff.h"
#include "change/copies.h"
#include "change/rename.h"

#include <stdlib.h>

int load_path_diff(struct repo *r, const char *path, bool cached,
		   const struct diff_opts *opts, struct fdiff **out,
		   struct strbuf *note)
{
	char *src = cached ? staged_rename_source(r, path) :
			     worktree_rename_source(r, path);
	int rc;

	*out = NULL;
	if (!src)
		rc = load_diff_opts(r, path, cached, opts, out);
	else if (cached)
		rc = staged_rename_diff(r, src, path, opts, out);
	else
		rc = rename_diff(r, src, path, opts, out);
	if (!rc && src)
		sb_addf(note, "renamed from %s%s", src,
			cached ? "" : " (the move is not staged yet)");
	if (!rc && !src && *out && (*out)->is_new) {
		char *c = copy_source(r, path, cached, *out);

		if (c)
			sb_addf(note, "new file, a copy of %s", c);
		free(c);
	}
	free(src);
	return rc;
}
