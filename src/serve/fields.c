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
/* The longest name of a branch that again can bring back. */
#define BRANCH_MAX 1024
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

/* The string of key, 0 with *s NULL without it, -1 when it is a list. */
static int want_str(struct repo *r, const struct json_obj *q, const char *key,
		    const char **s)
{
	size_t i;

	*s = NULL;
	for (i = 0; i < q->n && strcmp(q->f[i].key, key); i++)
		;
	if (i == q->n)
		return 0;
	if (q->f[i].is_list)
		return repo_err(r, "\"%s\" takes a string, as again has it",
				key);
	*s = q->f[i].str;
	return 0;
}

int want_branch(struct repo *r, const struct json_obj *q, const char **branch)
{
	const unsigned char *p;

	if (want_str(r, q, "branch", branch))
		return -1;
	if (!*branch)
		return 0;
	for (p = (const unsigned char *)*branch; *p && *p >= ' ' && *p != 127;
	     p++)
		;
	if (!*p && p - (const unsigned char *)*branch <= BRANCH_MAX)
		return 0;
	*branch = NULL;
	return repo_err(r, "\"branch\" takes the name of a branch, as again "
			   "has it");
}

int want_index(struct repo *r, const struct json_obj *q, const char **index)
{
	const char *s;
	size_t dig;

	if (want_str(r, q, "index", index))
		return -1;
	s = *index;
	if (!s)
		return 0;
	/* 40 hex digits of the index's checksum, a dash and its size */
	dig = strlen(s) > 41 ? strspn(s + 41, "0123456789") : 0;
	if (strspn(s, "0123456789abcdef") == 40 && s[40] == '-' && dig &&
	    dig <= 20 && !s[41 + dig])
		return 0;
	/* or, without a checksum, what stat says of the file */
	if (!strncmp(s, "file:", 5) && strlen(s) < 160 &&
	    strspn(s + 5, "0123456789.-") == strlen(s + 5))
		return 0;
	*index = NULL;
	return repo_err(r, "\"index\" takes the stamp of the index, as "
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
