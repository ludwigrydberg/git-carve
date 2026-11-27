// SPDX-License-Identifier: MIT
/* Points where a test stops git carve, for races without sleeps. */
#include "base/testpoint.h"
#include "base/util.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void test_point(const char *name)
{
	const char *env = getenv("GIT_CARVE_PAUSE"), *colon, *p;
	struct strbuf path = STRBUF_INIT;
	size_t len = strlen(name);
	bool named = false;
	char c = '\n';
	int fd;

	if (!env)
		return;
	/* "<name>+<name>...:<dir>", names with a colon of their own */
	colon = strrchr(env, ':');
	if (!colon)
		return;
	for (p = env; p < colon && !named;) {
		const char *plus = memchr(p, '+', (size_t)(colon - p));
		const char *end = plus ? plus : colon;

		named = (size_t)(end - p) == len && !strncmp(p, name, len);
		p = end + 1;
	}
	if (!named)
		return;
	/* here: the open blocks until the test reads */
	sb_addf(&path, "%s/at", colon + 1);
	fd = open(path.buf, O_WRONLY);
	if (fd >= 0) {
		if (write(fd, &c, 1) < 0)
			c = 0;
		close(fd);
	}
	/* and on when the test says so */
	sb_reset(&path);
	sb_addf(&path, "%s/go", colon + 1);
	fd = open(path.buf, O_RDONLY);
	if (fd >= 0) {
		if (read(fd, &c, 1) < 0)
			c = 0;
		close(fd);
	}
	sb_release(&path);
}

bool test_flag(const char *name)
{
	const char *p = getenv("GIT_CARVE_TEST_FLAGS");
	size_t len = strlen(name);

	while (p && *p) {
		const char *comma = strchr(p, ',');
		size_t n = comma ? (size_t)(comma - p) : strlen(p);

		if (n == len && !strncmp(p, name, len))
			return true;
		p = comma ? comma + 1 : NULL;
	}
	return false;
}
