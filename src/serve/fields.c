// SPDX-License-Identifier: MIT
/*
 * The fields of the requests and answers of git-carve-serve, for its
 * operations: what a request must have, and paths that stay in the work
 * tree.
 */
#include "serve/fields.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* a path field outside the work tree */
#define NOT_A_PATH_MSG "'%s' is no path in the work tree"

const char *need_str(struct repo *r, const struct json_obj *q, const char *key)
{
	const char *s = json_get(q, key);

	if (!s)
		repo_err(r, "the request needs \"%s\"", key);
	return s;
}

/*
 * Whether p is a path in the work tree, relative to its top: not
 * absolute, not up out of it with .., and not into a .git (in any case,
 * as a file system without case has it), whose config and hooks would
 * let a request run commands.
 */
static bool inside(const char *p)
{
	const char *s = p;

	if (!*p || *p == '/')
		return false;
	while (*s) {
		size_t n = strcspn(s, "/");

		if (n == 2 && s[0] == '.' && s[1] == '.')
			return false;
		if (n == 4 && !strncasecmp(s, ".git", 4))
			return false;
		s += n;
		s += *s == '/';
	}
	return true;
}

int want_head(struct repo *r, const struct json_obj *q, const char **head)
{
	size_t i, n;

	*head = NULL;
	for (i = 0; i < q->n && strcmp(q->f[i].key, "head"); i++)
		;
	if (i == q->n)
		return 0;
	*head = q->f[i].is_list ? NULL : q->f[i].str;
	n = *head ? strlen(*head) : 0;
	/* SHA-1 or SHA-256, as git gave it */
	if ((n == 40 || n == 64) && strspn(*head, "0123456789abcdef") == n)
		return 0;
	*head = NULL;
	return repo_err(r, "\"head\" takes the full id of a commit, as "
			   "again has it");
}

const char *need_path(struct repo *r, const struct json_obj *q, const char *key)
{
	const char *p = need_str(r, q, key);

	if (p && !inside(p)) {
		repo_err(r, NOT_A_PATH_MSG, p);
		return NULL;
	}
	return p;
}

const struct argv *need_paths(struct repo *r, const struct json_obj *q,
			      const char *key)
{
	const struct argv *l = json_get_list(q, key);
	size_t i;

	if (!l || !l->n) {
		repo_err(r, "the request needs \"%s\", a list of paths", key);
		return NULL;
	}
	for (i = 0; i < l->n; i++)
		if (!inside(l->v[i])) {
			repo_err(r, NOT_A_PATH_MSG, l->v[i]);
			return NULL;
		}
	return l;
}

struct line_sel *need_lines(struct repo *r, const struct json_obj *q, size_t *n)
{
	const struct argv *e = json_get_list(q, "expects");
	const struct argv *p = need_paths(r, q, "paths");
	const struct argv *s = json_get_list(q, "sels");
	struct line_sel *v;
	size_t i;

	if (!p)
		return NULL;
	if (!s || s->n != p->n || (e && e->n != p->n)) {
		repo_err(r, "the request needs one of sels (and expects) for "
			    "each of paths");
		return NULL;
	}
	v = xcalloc(p->n, sizeof(*v));
	for (i = 0; i < p->n; i++) {
		v[i].path = p->v[i];
		v[i].sel = s->v[i];
		v[i].expect = e && *e->v[i] ? e->v[i] : NULL;
	}
	*n = p->n;
	return v;
}

void add_msg(struct strbuf *out, const char *text)
{
	json_add_field(out, "msg", text, strlen(text));
}
