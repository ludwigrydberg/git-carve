// SPDX-License-Identifier: MIT
/*
 * The arguments every parsed git diff gets, which make its output the same
 * whatever the user's configuration, and the options and patterns of the
 * views as arguments.
 */
#include "base/git.h"
#include "read/diffload.h"
#include "unit.h"

#include <stdlib.h>

/* The arguments of a, separated by spaces. */
static char *joined(const struct argv *a)
{
	struct strbuf sb = STRBUF_INIT;
	size_t i;

	for (i = 0; i < a->n; i++)
		sb_addf(&sb, "%s%s", i ? " " : "", a->v[i]);
	if (!sb.buf)
		sb_adds(&sb, "");
	return sb_detach(&sb);
}

static void check_args(const struct argv *a, const char *want)
{
	char *got = joined(a);

	CHECK_STR(got, want);
	free(got);
}

/* Prefixes, colours, external diffs and textconv off, and quoted paths too. */
static void test_diff_args(void)
{
	struct argv a = ARGV_INIT;

	push_diff_args(&a);
	check_args(&a, "-c core.quotePath=false -c diff.noprefix=false "
		       "-c diff.mnemonicPrefix=false diff --no-color "
		       "--no-ext-diff --no-textconv --src-prefix=a/ "
		       "--dst-prefix=b/ -U3");
	argv_clear(&a);
}

static void test_diff_opts(void)
{
	struct diff_opts o = DIFF_OPTS_INIT;
	struct argv a = ARGV_INIT;

	push_diff_opts(&a, NULL);
	check_args(&a, "");
	/* the default context is push_diff_args' -U3 already */
	push_diff_opts(&a, &o);
	check_args(&a, "");
	o.context = 0;
	push_diff_opts(&a, &o);
	check_args(&a, "-U0");
	argv_clear(&a);
	o.context = 10;
	o.function_context = true;
	o.ignore_ws = true;
	push_diff_opts(&a, &o);
	check_args(&a, "-U10 -W -w");
	argv_clear(&a);
}

static void test_excludes(void)
{
	char *excl[] = { "*.o", "/build/*", "docs/x", "" };
	char *only[] = { "a b.c", "dir/x" };
	struct diff_opts o = DIFF_OPTS_INIT;
	struct argv a = ARGV_INIT;

	push_diff_excludes(&a, NULL);
	push_diff_excludes(&a, &o);
	check_args(&a, "");
	/* paths taken literally, so a name with * or : is just a name */
	o.only = only;
	o.nonly = 2;
	push_diff_excludes(&a, &o);
	check_args(&a, "-- :(literal)a b.c :(literal)dir/x");
	argv_clear(&a);
	/*
	 * a name anywhere, a path from the top with its leading slash
	 * dropped, and an empty pattern left out
	 */
	o.nonly = 0;
	o.exclude = excl;
	o.nexclude = 4;
	push_diff_excludes(&a, &o);
	check_args(&a, "-- :(exclude,glob)**/*.o :(exclude,glob)build/* "
		       ":(exclude,glob)docs/x");
	argv_clear(&a);
}

static void test_path_matches(void)
{
	char *pats[] = { "", "*.min.js", "/vendor/*", "docs/*.png" };

	CHECK(!path_matches("a.c", pats, 0));
	CHECK(!path_matches("a.c", pats, 1));
	/* a name in any directory */
	CHECK(path_matches("app.min.js", pats, 4));
	CHECK(path_matches("web/js/app.min.js", pats, 4));
	CHECK(!path_matches("app.js", pats, 4));
	/* a path from the top, a leading slash dropped */
	CHECK(path_matches("vendor/lib.c", pats, 4));
	CHECK(!path_matches("src/vendor/lib.c", pats, 4));
	/* * does not cross a slash in a path */
	CHECK(!path_matches("vendor/x/lib.c", pats, 4));
	CHECK(path_matches("docs/a.png", pats, 4));
	CHECK(!path_matches("docs/img/a.png", pats, 4));
}

static void test_stopped(void)
{
	struct diff_opts o = DIFF_OPTS_INIT;
	enum run_stop st = RUN_DONE;
	struct run_opts ro = { 0 };

	CHECK(!diff_stopped(NULL));
	CHECK(!diff_stopped(&o));
	o.lim.stopped = &st;
	CHECK(!diff_stopped(&o));
	st = RUN_LIMIT;
	CHECK(diff_stopped(&o));
	st = RUN_CANCELLED;
	CHECK(diff_stopped(&o));
	/* the limits go on to the run */
	o.lim.max_lines = 42;
	diff_run_opts(&o, &ro);
	CHECK_INT(ro.lim.max_lines, 42);
	CHECK(ro.lim.stopped == &st);
	diff_run_opts(NULL, &ro);
	CHECK_INT(ro.lim.max_lines, 42);
}

int main(void)
{
	RUN(test_diff_args);
	RUN(test_diff_opts);
	RUN(test_excludes);
	RUN(test_path_matches);
	RUN(test_stopped);
	return unit_done("diffload");
}
