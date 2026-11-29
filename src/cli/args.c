// SPDX-License-Identifier: MIT
/* The arguments of the commands, paths and options. */
#include "cli/args.h"
#include "base/git.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * The physical path of arg, its directory resolved with realpath() since
 * the file itself may not exist. NULL if that fails.
 */
static char *physical_path(const char *arg)
{
	const char *slash = strrchr(arg, '/');
	char *dir = xstrndup(arg, slash == arg ? 1 : (size_t)(slash - arg));
	char buf[PATH_MAX], *res = NULL;

	if (realpath(dir, buf)) {
		struct strbuf sb = STRBUF_INIT;

		sb_addf(&sb, "%s/%s", strcmp(buf, "/") ? buf : "", slash + 1);
		res = sb_detach(&sb);
	}
	free(dir);
	return res;
}

char *resolve_path(struct repo *r, const char *arg)
{
	struct strbuf full = STRBUF_INIT, out = STRBUF_INIT;
	size_t toplen = strlen(r->top);
	const char *p;

	if (arg[0] == '/') {
		char *real = NULL;

		if (strncmp(arg, r->top, toplen) ||
		    (arg[toplen] != '/' && arg[toplen])) {
			/* maybe through a symlink (/tmp on macOS) */
			real = physical_path(arg);
			if (!real || strncmp(real, r->top, toplen) ||
			    (real[toplen] != '/' && real[toplen])) {
				free(real);
				return NULL;
			}
			arg = real;
		}
		sb_adds(&full, arg + toplen);
		free(real);
	} else {
		sb_adds(&full, r->prefix);
		sb_adds(&full, arg);
	}
	p = full.buf;
	while (*p) {
		const char *slash = strchr(p, '/');
		size_t n;

		n = slash ? (size_t)(slash - p) : strlen(p);

		if (n == 0 || (n == 1 && p[0] == '.')) {
			/* skip */
		} else if (n == 2 && p[0] == '.' && p[1] == '.') {
			char *last;

			if (!out.len) {
				sb_release(&full);
				sb_release(&out);
				return NULL;
			}
			last = strrchr(out.buf, '/');
			out.len = last ? (size_t)(last - out.buf) : 0;
			out.buf[out.len] = '\0';
		} else {
			if (out.len)
				sb_addch(&out, '/');
			sb_add(&out, p, n);
		}
		p += n;
		if (*p == '/')
			p++;
	}
	sb_release(&full);
	if (!out.len) {
		sb_release(&out);
		return NULL;
	}
	return sb_detach(&out);
}

char *path_arg(struct repo *r, const char *arg)
{
	char *p = resolve_path(r, arg);

	if (!p)
		repo_err(r, OUTSIDE_MSG, arg);
	return p;
}

int usage_err(struct repo *r, const char *u)
{
	return repo_err(r, "usage: git carve %s", u);
}

int parse_args(struct repo *r, int argc, char **argv, const struct opt *opts,
	       const char **pos, int max, const char *usage)
{
	bool dashdash = false;
	int i, np = 0;

	for (i = 1; i < argc; i++) {
		const char *a = argv[i];
		const struct opt *o;
		size_t nl = 0;

		if (dashdash || a[0] != '-' || !a[1]) {
			if (np == max)
				return usage_err(r, usage);
			pos[np++] = a;
			continue;
		}
		if (!strcmp(a, "--")) {
			dashdash = true;
			continue;
		}
		for (o = opts; o && o->name; o++) {
			nl = strlen(o->name);
			if (!strcmp(a, o->name) ||
			    (o->alias && !strcmp(a, o->alias)) ||
			    (o->arg && !strncmp(a, o->name, nl) &&
			     a[nl] == '=') ||
			    /*
			     * a short option with its value, such as -U5
			     * or -mmsg
			     */
			    (o->arg && o->alias && !o->alias[2] &&
			     !strncmp(a, o->alias, 2) && a[2]))
				break;
		}
		if (!o || !o->name) {
			if (a[1] == 'L') {
				repo_err(r,
					 "'%s': selections are now n<N> (new "
					 "side) and o<N> (old side), e.g. "
					 "o12,n12",
					 a);
				return -1;
			}
			repo_err(r, "unknown option '%s'; usage: git carve %s",
				 a, usage);
			return -1;
		}
		if (o->flag) {
			*o->flag = true;
		} else if (!o->arg) {
			/* an option of neither kind, a mistake in its table */
			repo_err(r, "option '%s' has no use", a);
			return -1;
		} else if (o->alias && !o->alias[2] && a[1] != '-' && a[2]) {
			*o->arg = a + 2;
		} else if (!strncmp(a, o->name, nl) && a[nl] == '=') {
			*o->arg = a + nl + 1;
		} else if (i + 1 < argc) {
			*o->arg = argv[++i];
		} else {
			repo_err(r, "option '%s' needs a value", a);
			return -1;
		}
	}
	return np;
}
