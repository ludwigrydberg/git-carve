// SPDX-License-Identifier: MIT
/*
 * The operations of git-carve-serve on the work tree and the index:
 * lines and files staged, unstaged and thrown away, conflicts, and the
 * message being written. Lines come with the id of the diff they were
 * chosen from ("expect"), and nothing happens when it changed since.
 */
#include "serve/requests.h"
#include "change/patch.h"
#include "read/status.h"
#include "ops/worktree.h"
#include "shared/message.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int lines(struct repo *r, const struct json_obj *q, enum patch_dir dir)
{
	size_t n = 0;
	struct line_sel *v = need_lines(r, q, &n);
	int rc = v ? stage_batch(r, v, n, dir) : -1;

	free(v);
	return rc;
}

/*
 * stage: the lines sels of paths' unstaged diffs (with the ids expects),
 * all of them or none.
 */
int req_stage(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	return lines(r, q, PATCH_STAGE);
}

/* unstage: the same with the staged diffs. */
int req_unstage(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	return lines(r, q, PATCH_UNSTAGE);
}

/* stage-file and unstage-file: whole files, all of them in one git. */
int req_stage_file(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const struct argv *p = need_paths(r, q, "paths");

	return p ? stage_files(r, (const char *const *)p->v, p->n) : -1;
}

int req_unstage_file(struct repo *r, const struct json_obj *q,
		     struct strbuf *out)
{
	const struct argv *p = need_paths(r, q, "paths");

	return p ? unstage_files(r, (const char *const *)p->v, p->n) : -1;
}

/*
 * discard: the unstaged lines sels of paths out of the work tree, every
 * diff id checked before a line goes.
 */
int req_discard(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	size_t n = 0;
	struct line_sel *v = need_lines(r, q, &n);
	int rc = v ? worktree_discard_batch(r, v, n) : -1;

	free(v);
	return rc;
}

/* discard-file: every unstaged change of the files. */
int req_discard_file(struct repo *r, const struct json_obj *q,
		     struct strbuf *out)
{
	const struct argv *p = need_paths(r, q, "paths");
	struct line_sel *v;
	size_t i;
	int rc;

	if (!p)
		return -1;
	/* all files or none, as a discard of lines (an empty sel) */
	v = xcalloc(p->n + 1, sizeof(*v));
	for (i = 0; i < p->n; i++)
		v[i] = (struct line_sel){ p->v[i], "", NULL };
	rc = worktree_discard_batch(r, v, p->n);
	free(v);
	return rc;
}

/* remove: git rm of the files. */
int req_remove(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const struct argv *p = need_paths(r, q, "paths");
	size_t i;

	for (i = 0; p && i < p->n; i++)
		if (worktree_remove(r, p->v[i]))
			return -1;
	return p ? 0 : -1;
}

/* ignore: never list the untracked files again. */
int req_ignore(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const struct argv *p = need_paths(r, q, "paths");
	size_t i;

	for (i = 0; p && i < p->n; i++)
		if (exclude_untracked(r, p->v[i]))
			return -1;
	return p ? 0 : -1;
}

/* resolve: side "ours" or "theirs" of conflict n of path (all: 0). */
int req_resolve(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const char *path = need_path(r, q, "path");
	const char *side = path ? need_str(r, q, "side") : NULL;
	const char *num = json_get(q, "n");
	int n = 0;

	if (!side)
		return -1;
	if (num && (parse_int(num, NULL, &n) || n < 0))
		return repo_err(r, "n counts the conflicts from 1, not '%s'",
				num);
	if (strcmp(side, "ours") && strcmp(side, "theirs"))
		return repo_err(r, "side is ours or theirs, not '%s'", side);
	return worktree_resolve(r, path, n, !strcmp(side, "theirs"));
}

/*
 * substitute: expr (s/a/b/[gi]) on the lines sel of path's unstaged diff,
 * or with all on the whole file.
 */
int req_substitute(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const char *path = need_path(r, q, "path");
	const char *expr = path ? need_str(r, q, "expr") : NULL;
	bool all = json_get_bool(q, "all");
	const char *sel = NULL;
	char msg[48];
	int n;

	if (!expr || (!all && !(sel = need_str(r, q, "sel"))))
		return -1;
	n = worktree_substitute(r, path, sel, expr, json_get(q, "expect"));
	if (n < 0)
		return -1;
	snprintf(msg, sizeof(msg), "%d line%s changed", n, n == 1 ? "" : "s");
	add_msg(out, msg);
	return 0;
}

/*
 * set-message: the message being written is text, with comment as its
 * comment character when given (that of the template it started from).
 */
int req_set_message(struct repo *r, const struct json_obj *q,
		    struct strbuf *out)
{
	const char *t = need_str(r, q, "text");
	const char *c = json_get(q, "comment");

	if (!t || draft_write(r, t, strlen(t)))
		return -1;
	return c && strlen(c) == 1 ? draft_set_comment_char(r, c[0]) : 0;
}

/* clear-message: there is no message being written. */
int req_clear_message(struct repo *r, const struct json_obj *q,
		      struct strbuf *out)
{
	draft_remove(r);
	return 0;
}
