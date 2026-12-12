// SPDX-License-Identifier: MIT
/* Points where a test stops git carve, for races without sleeps. */
#include "base/testpoint.h"
#include "base/util.h"

#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * The n-th point of GIT_CARVE_KILL_AT kills git carve, see test_point.
 * The points so far are the lines of the file, which keeps no count in
 * the process.
 */
static void kill_point(const char *name)
{
	const char *env = getenv("GIT_CARVE_KILL_AT"), *colon;
	struct strbuf seen = STRBUF_INIT;
	long at, lines = 0;
	char *end;
	size_t i;
	int fd;

	if (!env)
		return;
	at = strtol(env, &end, 10);
	/* the file after the last colon, as names have colons of their own */
	colon = strrchr(env, ':');
	if (!colon)
		return;
	fd = open(colon + 1, O_WRONLY | O_CREAT | O_APPEND, 0666);
	if (fd < 0)
		return;
	if (write(fd, name, strlen(name)) < 0 || write(fd, "\n", 1) < 0)
		at = 0;
	close(fd);
	/* a name instead of a number: the first point of that name */
	if (end == env)
		at = (size_t)(colon - env) == strlen(name) &&
		     !strncmp(env, name, strlen(name));
	else if (!read_file(colon + 1, &seen))
		for (i = 0; i < seen.len; i++)
			lines += seen.buf[i] == '\n';
	sb_release(&seen);
	if ((end == env && at) || (end != env && at && lines == at))
		raise(SIGKILL);
}

void test_point(const char *name)
{
	const char *env = getenv("GIT_CARVE_PAUSE"), *colon, *p;
	struct strbuf path = STRBUF_INIT;
	size_t len = strlen(name);
	bool named = false;
	char c = '\n';
	int fd;

	kill_point(name);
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

bool test_flag_of(const char *prefix, const char *name)
{
	const char *p = getenv("GIT_CARVE_TEST_FLAGS");
	size_t plen, len;

	if (!p)
		return false;
	plen = strlen(prefix);
	len = strlen(name);
	while (p && *p) {
		const char *comma = strchr(p, ',');
		size_t n = comma ? (size_t)(comma - p) : strlen(p);

		if (n == plen + len && !strncmp(p, prefix, plen) &&
		    !strncmp(p + plen, name, len))
			return true;
		p = comma ? comma + 1 : NULL;
	}
	return false;
}

bool test_flag(const char *name)
{
	return test_flag_of("", name);
}
