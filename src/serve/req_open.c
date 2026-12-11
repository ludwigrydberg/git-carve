// SPDX-License-Identifier: MIT
/*
 * What E opens from a commit: where one of its lines is in the work tree,
 * for Vim to open with :edit +N.
 */
#include "serve/requests.h"
#include "read/diffload.h"
#include "read/linemap.h"
#include "shared/cdiff.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void add_place(struct strbuf *out, const char *path, int line,
		      bool moved)
{
	json_add_field(out, "path", path, strlen(path));
	sb_addf(out, ",\"line\":%d,\"moved\":%s", line,
		moved ? "true" : "false");
	if (moved)
		add_msg(out, PLACE_MOVED_MSG);
}

/*
 * place: where line of path in commit is in the work tree (without a
 * line the first the commit changes), answered as path, line and moved.
 * Without a commit the first line the work tree changes in path.
 */
int req_place(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const char *c = json_get(q, "commit"), *path, *l;
	struct strbuf note = STRBUF_INIT;
	struct fdiff *fd = NULL;
	struct wt_place p;
	int line, rc;

	path = need_path(r, q, "path");
	if (!path)
		return -1;
	/* without a commit, the work tree's first change */
	if (!c || !*c) {
		rc = worktree_first_line(r, path, &line);
		if (!rc)
			add_place(out, path, line, false);
		return rc;
	}
	l = json_get(q, "line");
	if (!l || parse_int(l, NULL, &line))
		line = 0;
	rc = line > 0 ? 0 : load_commit_path_diff(r, c, path, NULL, &fd, &note);
	if (!rc && line < 1)
		line = fdiff_first_line(fd);
	if (!rc)
		rc = worktree_place(r, c, path, line, &p);
	if (!rc) {
		add_place(out, p.path, p.line, p.moved);
		free(p.path);
	}
	if (fd)
		fdiff_free(fd);
	free(fd);
	sb_release(&note);
	return rc;
}
