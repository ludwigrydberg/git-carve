// SPDX-License-Identifier: MIT
#include "ops/absorbmatch.h"
#include "read/diff.h"
#include "unit.h"

#include <stdlib.h>
#include <string.h>

#define C1 "1111111111111111111111111111111111111111"
#define C2 "2222222222222222222222222222222222222222"

/* A -U0 diff of a.c with a change, a deletion and an addition. */
static const char *diff_now = "diff --git a/a.c b/a.c\n"
			      "--- a/a.c\n"
			      "+++ b/a.c\n"
			      "@@ -2 +2 @@\n"
			      "-two\n"
			      "+TWO\n"
			      "@@ -5,2 +4,0 @@\n"
			      "-five\n"
			      "-six\n"
			      "@@ -9,0 +8,2 @@\n"
			      "+new\n"
			      "+more\n";

static struct fdiff *parse(const char *text, size_t *n)
{
	struct strbuf err = STRBUF_INIT;
	struct fdiff *fd = NULL;

	CHECK_INT(diff_parse(text, strlen(text), &fd, n, &err), 0);
	sb_release(&err);
	return fd;
}

static void test_spec_and_body(void)
{
	size_t n;
	struct fdiff *fd = parse(diff_now, &n);
	char *s;

	CHECK_INT((int)n, 1);
	CHECK_INT((int)fd->nhunks, 3);
	s = absorb_hunk_spec(&fd->hunks[0]);
	CHECK_STR(s, "o2-2,n2-2");
	free(s);
	/* only the old side, only the new side */
	s = absorb_hunk_spec(&fd->hunks[1]);
	CHECK_STR(s, "o5-6");
	free(s);
	s = absorb_hunk_spec(&fd->hunks[2]);
	CHECK_STR(s, "n8-9");
	free(s);
	s = absorb_hunk_body(&fd->hunks[0]);
	CHECK_STR(s, "-two\n+TWO\n");
	free(s);
	fdiff_free_array(fd, n);
}

static void test_no_eol_body(void)
{
	size_t n;
	struct fdiff *fd = parse("diff --git a/b b/b\n--- a/b\n+++ b/b\n"
				 "@@ -1 +1 @@\n-x\n\\ No newline at end of "
				 "file\n+x\n",
				 &n);
	char *s = absorb_hunk_body(&fd->hunks[0]);

	/* a line without its newline is not the same as one with it */
	CHECK_STR(s, "-x\n\\\n+x\n");
	free(s);
	fdiff_free_array(fd, n);
}

/* The plan of three blocks of a.c, two into C1 and one into C2. */
static void plan(const struct fdiff *fd, struct absorb_hunk *v)
{
	size_t i;

	memset(v, 0, 3 * sizeof(*v));
	for (i = 0; i < 3; i++) {
		v[i].path = (char *)"a.c";
		v[i].new_start = fd->hunks[i].new_start;
		v[i].new_count = fd->hunks[i].new_count;
		v[i].body = absorb_hunk_body(&fd->hunks[i]);
	}
	v[0].target = (char *)C1;
	v[1].target = (char *)C2;
	v[2].target = (char *)C1;
}

static void plan_free(struct absorb_hunk *v)
{
	size_t i;

	for (i = 0; i < 3; i++)
		free(v[i].body);
}

static void test_target_spec(void)
{
	struct strbuf spec = STRBUF_INIT;
	struct absorb_hunk v[3];
	struct fdiff *fd;
	int count = 0;
	size_t n;

	fd = parse(diff_now, &n);
	plan(fd, v);
	absorb_target_spec(v, 3, C1, fd, &spec, &count);
	CHECK_STR(spec.buf, "o2-2,n2-2,n8-9");
	CHECK_INT(count, 2);
	sb_reset(&spec);
	count = 0;
	absorb_target_spec(v, 3, C2, fd, &spec, &count);
	CHECK_STR(spec.buf, "o5-6");
	CHECK_INT(count, 1);
	/* another file's blocks are not these */
	v[1].path = (char *)"b.c";
	sb_reset(&spec);
	count = 0;
	absorb_target_spec(v, 3, C2, fd, &spec, &count);
	CHECK_INT((int)spec.len, 0);
	CHECK_INT(count, 0);
	plan_free(v);
	fdiff_free_array(fd, n);
	sb_release(&spec);
}

static void test_plan_holds(void)
{
	static const char *moved = "diff --git a/a.c b/a.c\n"
				   "--- a/a.c\n"
				   "+++ b/a.c\n"
				   "@@ -2 +2 @@\n"
				   "-two\n"
				   "+TWO\n"
				   "@@ -5,2 +4,0 @@\n"
				   "-five\n"
				   "-six\n"
				   "@@ -9,0 +8,2 @@\n"
				   "+new\n"
				   "+changed\n";
	char *targets[] = { (char *)C1, (char *)C2 };
	struct absorb_hunk v[3];
	struct fdiff *fd, *fd2;
	struct repo r = { 0 };
	size_t n, n2;

	fd = parse(diff_now, &n);
	plan(fd, v);
	CHECK_INT(absorb_plan_holds(&r, v, 3, targets, 2, fd, n), 0);
	/* a block without a target is not looked for */
	v[1].target = NULL;
	CHECK_INT(absorb_plan_holds(&r, v, 3, targets, 2, fd, n), 0);
	v[1].target = (char *)C2;
	/* same place, other lines: the file changed since the plan */
	fd2 = parse(moved, &n2);
	CHECK_INT(absorb_plan_holds(&r, v, 3, targets, 2, fd2, n2), -1);
	CHECK(strstr(r.err.buf, "files changed since the plan") != NULL);
	/* a block gone */
	fdiff_free_array(fd2, n2);
	fd2 = parse("diff --git a/a.c b/a.c\n--- a/a.c\n+++ b/a.c\n"
		    "@@ -2 +2 @@\n-two\n+TWO\n",
		    &n2);
	CHECK_INT(absorb_plan_holds(&r, v, 3, targets, 2, fd2, n2), -1);
	fdiff_free_array(fd2, n2);
	plan_free(v);
	fdiff_free_array(fd, n);
	sb_release(&r.err);
	sb_release(&r.err_detail);
}

int main(void)
{
	RUN(test_spec_and_body);
	RUN(test_no_eol_body);
	RUN(test_target_spec);
	RUN(test_plan_holds);
	return unit_done("test_absorb");
}
