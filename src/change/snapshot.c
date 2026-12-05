// SPDX-License-Identifier: MIT
/* The index file copied, and a copy published, for operations of steps. */
#include "change/snapshot.h"
#include "base/carvelock.h"
#include "base/testpoint.h"

#include <errno.h>
#include <stdint.h>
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
	c->mtime = st.st_mtime;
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
	if (index_lock_mine(r, lock.buf)) {
		close(fd);
		unlink(lock.buf);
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
	/* noted again, as the data changed its time and size */
	if (index_lock_mine(r, lock.buf)) {
		unlink(lock.buf);
		goto out;
	}
	test_point("index:put");
	if (rename(lock.buf, path)) {
		unlink(lock.buf);
		repo_err(r, RESTORE_FAILED_MSG);
		goto out;
	}
	rc = 0;
out:
	index_lock_done(r);
	sb_release(&lock);
	return rc;
}

void index_copy_release(struct index_copy *c)
{
	sb_release(&c->data);
	c->exists = false;
}

static uint32_t be32(const unsigned char *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
	       (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

/* The end of the entries of an index of version ver, or 0 if bad. */
static size_t entries_end(const unsigned char *d, size_t len, uint32_t ver,
			  uint32_t n, size_t hashlen)
{
	size_t pos = 12, i;

	for (i = 0; i < n; i++) {
		size_t fixed = 40 + hashlen + 2, name;
		unsigned flags;

		if (pos + fixed > len)
			return 0;
		flags = (unsigned)d[pos + 40 + hashlen] << 8 |
			d[pos + 40 + hashlen + 1];
		if (ver >= 3 && (flags & 0x4000))
			fixed += 2;
		if (pos + fixed > len)
			return 0;
		if (ver == 4) {
			/* a varint (how much of the last name goes), a suffix */
			size_t p = pos + fixed;

			while (p < len && (d[p] & 0x80))
				p++;
			p++;
			while (p < len && d[p])
				p++;
			if (p >= len)
				return 0;
			pos = p + 1;
			continue;
		}
		name = flags & 0xfff;
		if (name == 0xfff) {
			const unsigned char *z =
				memchr(d + pos + fixed, 0, len - pos - fixed);

			if (!z)
				return 0;
			name = (size_t)(z - (d + pos + fixed));
		}
		/* padded with 1 to 8 NULs to a multiple of 8 */
		pos += (fixed + name + 8) & ~(size_t)7;
		if (pos > len)
			return 0;
	}
	return pos;
}

bool index_root_tree(const struct index_copy *c, size_t hashlen, char *hex)
{
	const unsigned char *d = (const unsigned char *)c->data.buf;
	size_t len = c->data.len, pos, end, i;
	uint32_t ver;

	if (!c->exists || len < 12 + hashlen || memcmp(d, "DIRC", 4))
		return false;
	ver = be32(d + 4);
	if (ver < 2 || ver > 4)
		return false;
	pos = entries_end(d, len, ver, be32(d + 8), hashlen);
	if (!pos)
		return false;
	end = len - hashlen;
	while (pos + 8 <= end) {
		const unsigned char *t = d + pos + 8, *nl;
		uint32_t size = be32(d + pos + 4);

		if (pos + 8 + size > end)
			return false;
		if (memcmp(d + pos, "TREE", 4)) {
			pos += 8 + size;
			continue;
		}
		/* the root first: "" NUL "<entries> <subtrees>" LF <oid> */
		if (!size || t[0])
			return false;
		nl = memchr(t, '\n', size);
		if (!nl || t[1] == '-' || (size_t)(nl + 1 - t) + hashlen > size)
			return false;
		for (i = 0; i < hashlen; i++) {
			hex[2 * i] = "0123456789abcdef"[nl[1 + i] >> 4];
			hex[2 * i + 1] = "0123456789abcdef"[nl[1 + i] & 15];
		}
		hex[2 * hashlen] = '\0';
		return true;
	}
	return false;
}
