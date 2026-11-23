/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ARGS_H
#define CARVE_ARGS_H

#include "base/git.h"

/* Paths and options on the command line. */

#define OUTSIDE_MSG "'%s' is outside the work tree"
/*
 * Turn a path given relative to the user's cwd into a path relative to
 * the top level (we chdir'ed there at startup). Handles "." and "..".
 */
char *resolve_path(struct repo *r, const char *arg);
char *path_arg(struct repo *r, const char *arg);
int usage_err(struct repo *r, const char *u);

struct opt {
	const char *name;  /* "--cached" */
	const char *alias; /* short form such as "-m", or NULL */
	const char **arg;  /* option takes an argument, stored here */
	bool *flag;	   /* or it is a flag */
};

/*
 * Split argv[1..] into options and positional arguments. Options may come
 * anywhere before "--", "--name=value" and "-m value" both work, and a
 * lone "-" is positional (stdin). Selections never start with "-" and
 * cannot be mistaken for options. Returns the number of positional
 * arguments stored in pos, at most max, or -1 with a usage error.
 */
int parse_args(struct repo *r, int argc, char **argv, const struct opt *opts,
	       const char **pos, int max, const char *usage);

#endif
