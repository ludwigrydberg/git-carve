// SPDX-License-Identifier: MIT
/* The id of a diff and its rows as JSON, for editors. */
#include "read/diffjson.h"
#include "unit.h"

#include <stdlib.h>
#include <string.h>

/* The id of the one file of diff text d. */
static void id_of(const char *d, char *id)
{
	struct strbuf err = STRBUF_INIT;
	struct fdiff *fd = NULL;
	size_t n = 0;

	CHECK_INT(diff_parse(d, strlen(d), &fd, &n, &err), 0);
	CHECK_INT((int)n, 1);
	if (n == 1)
		fdiff_id(fd, id);
	fdiff_free_array(fd, n);
	sb_release(&err);
}

#define HEAD "diff --git a/f b/f\n--- a/f\n+++ b/f\n"

static void test_id(void)
{
	char a[FDIFF_ID_LEN + 1], b[FDIFF_ID_LEN + 1];

	id_of(HEAD "@@ -1,3 +1,3 @@\n x\n-y\n+Y\n z\n", a);
	CHECK_INT((int)strlen(a), FDIFF_ID_LEN);
	/* other context, the same changed lines */
	id_of(HEAD "@@ -2 +2 @@\n-y\n+Y\n", b);
	CHECK_STR(a, b);
	/* the same change one line further down */
	id_of(HEAD "@@ -2,3 +2,3 @@\n x\n-y\n+Y\n z\n", b);
	CHECK(strcmp(a, b) != 0);
	/* other text */
	id_of(HEAD "@@ -2 +2 @@\n-y\n+Z\n", b);
	CHECK(strcmp(a, b) != 0);
	/* the newline at the end */
	id_of(HEAD "@@ -2 +2 @@\n-y\n+Y\n\\ No newline at end of file\n", b);
	CHECK(strcmp(a, b) != 0);
}

static void test_json(void)
{
	static const char d[] = HEAD "@@ -9,2 +9,2 @@ fn\n x\n-\"y\"\n+Y\n";
	struct strbuf err = STRBUF_INIT, out = STRBUF_INIT;
	char id[FDIFF_ID_LEN + 1], want[64];
	struct fdiff *fd = NULL;
	size_t n = 0;

	CHECK_INT(diff_parse(d, strlen(d), &fd, &n, &err), 0);
	if (n != 1)
		return;
	fdiff_id(fd, id);
	diff_json(fd, "f", "renamed from e", &out);
	snprintf(want, sizeof(want), "{\"path\":\"f\",\"id\":\"%s\",", id);
	CHECK(!strncmp(out.buf, want, strlen(want)));
	CHECK(strstr(out.buf, "\"lineops\":true,\"note\":\"renamed from e\""));
	CHECK(strstr(out.buf,
		     "\"old\":[9,2],\"new\":[9,2],\"section\":\"fn\""));
	CHECK(strstr(out.buf,
		     "[\" \",9,9,\"x\",0],[\"-\",10,0,\"\\\"y\\\"\",0],"
		     "[\"+\",0,10,\"Y\",0]"));
	fdiff_free_array(fd, n);
	sb_release(&out);
	sb_release(&err);
}

int main(void)
{
	RUN(test_id);
	RUN(test_json);
	return unit_done("diffjson");
}
