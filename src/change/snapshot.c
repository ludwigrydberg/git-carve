// SPDX-License-Identifier: MIT
/* The index file copied, and a copy published, for operations of steps. */
#include "change/snapshot.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* the index could not be written */
#define RESTORE_FAILED_MSG "cannot write the index"

/* All of len bytes of p to fd, the index being written. */
static int write_index(int fd, const char *p, size_t len)
{
	while (len) {
		ssize_t n = write(fd, p, len);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return -1;
		p += n;
		len -= (size_t)n;
	}
	return 0;
}

int index_save(struct repo *r, struct index_copy *c)
{
	const char *path = repo_git_path(r, "index");
	struct stat st;

	sb_reset(&c->data);
	c->exists = false;
	if (!path)
		return repo_err(r, "cannot find the index");
	if (lstat(path, &st))
		return errno == ENOENT ? 0 :
					 repo_err(r, "cannot read %s", path);
	if (read_file(path, &c->data))
		return repo_err(r, "cannot read %s", path);
	c->exists = true;
	return 0;
}

/* Whether the index at path is c. */
static bool index_is(const char *path, const struct index_copy *c)
{
	struct strbuf now = STRBUF_INIT;
	struct stat st;
	bool same;

	if (lstat(path, &st))
		return !c->exists && errno == ENOENT;
	same = c->exists && !read_file(path, &now) && now.len == c->data.len &&
	       !memcmp(sb_str(&now), sb_str(&c->data), now.len);
	sb_release(&now);
	return same;
}

bool index_still(struct repo *r, const struct index_copy *c)
{
	const char *path = repo_git_path(r, "index");

	return path && index_is(path, c);
}

int index_publish(struct repo *r, const struct index_copy *c,
		  const struct index_copy *expect)
{
	const char *path = repo_git_path(r, "index");
	struct strbuf lock = STRBUF_INIT;
	int fd, rc = -1;

	if (!path)
		return repo_err(r, "cannot find the index");
	sb_addf(&lock, "%s.lock", path);
	/* the lock first: no git writes the index while it is compared */
	fd = open(lock.buf, O_WRONLY | O_CREAT | O_EXCL, 0666);
	if (fd < 0) {
		repo_err(r, "cannot write the index: %s is there", lock.buf);
		goto out;
	}
	if (!index_is(path, expect)) {
		close(fd);
		unlink(lock.buf);
		repo_err(r,
			 "the index was changed by another git meanwhile, "
			 "and it is left as that git wrote it: nothing done");
		goto out;
	}
	if (!c->exists) {
		close(fd);
		rc = unlink(path) && errno != ENOENT ?
			     repo_err(r, "cannot remove %s", path) :
			     0;
		unlink(lock.buf);
		goto out;
	}
	if (write_index(fd, c->data.buf, c->data.len) || close(fd)) {
		unlink(lock.buf);
		repo_err(r, RESTORE_FAILED_MSG);
		goto out;
	}
	if (rename(lock.buf, path)) {
		unlink(lock.buf);
		repo_err(r, RESTORE_FAILED_MSG);
		goto out;
	}
	rc = 0;
out:
	sb_release(&lock);
	return rc;
}

void index_copy_release(struct index_copy *c)
{
	sb_release(&c->data);
	c->exists = false;
}
