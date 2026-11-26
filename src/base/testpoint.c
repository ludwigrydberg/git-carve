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
	const char *env = getenv("GIT_CARVE_PAUSE"), *colon;
	struct strbuf path = STRBUF_INIT;
	size_t len = strlen(name);
	char c = '\n';
	int fd;

	if (!env || strncmp(env, name, len) || env[len] != ':')
		return;
	colon = env + len;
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
