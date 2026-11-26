// SPDX-License-Identifier: MIT
/* The lock that lets one operation of git carve run at a time. */
#include "base/carvelock.h"
#include "base/testpoint.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* How often and how long a held lock is tried again before the refusal. */
#define LOCK_TRIES 6
#define LOCK_PAUSE_MS 50

/* The holder written in the lock: "<pid> <host> <op>". */
struct holder {
	long pid;
	char host[256];
	char op[64];
};

static int read_holder(const char *path, struct holder *h)
{
	struct strbuf sb = STRBUF_INIT;
	const char *p;
	char *end;
	size_t n;

	memset(h, 0, sizeof(*h));
	if (read_file(path, &sb)) {
		sb_release(&sb);
		return -1;
	}
	h->pid = strtol(sb_str(&sb), &end, 10);
	p = end;
	if (end == sb_str(&sb) || *p++ != ' ') {
		sb_release(&sb);
		return -1;
	}
	n = strcspn(p, " \n");
	snprintf(h->host, sizeof(h->host), "%.*s", (int)n, p);
	p += n;
	if (*p == ' ') {
		p++;
		n = strcspn(p, " \n");
		snprintf(h->op, sizeof(h->op), "%.*s", (int)n, p);
	}
	sb_release(&sb);
	return 0;
}

/* Whether the holder's process is gone: on this host, and no such pid. */
static bool holder_gone(const struct holder *h)
{
	char host[256] = "";

	gethostname(host, sizeof(host) - 1);
	if (strcmp(h->host, host))
		return false;
	return kill((pid_t)h->pid, 0) && errno == ESRCH;
}

/* 0 when made, else the errno of the failure */
static int try_create(const char *path, const char *op)
{
	char host[256] = "", line[400];
	int fd, n;

	fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
	if (fd < 0)
		return errno;
	gethostname(host, sizeof(host) - 1);
	n = snprintf(line, sizeof(line), "%ld %s %s\n", (long)getpid(),
		     *host ? host : "-", op);
	if (n < 0 || write(fd, line, (size_t)n) != n) {
		close(fd);
		unlink(path);
		return EIO;
	}
	close(fd);
	return 0;
}

int carve_lock(struct repo *r, const char *op)
{
	int i, rc = -1;
	char *path;

	if (r->lock_depth++)
		return 0;
	if (mkdir(r->carve_dir, 0777) && errno != EEXIST) {
		r->lock_depth = 0;
		return repo_err(r, "cannot create %s", r->carve_dir);
	}
	path = carve_path(r, "lock");
	for (i = 0; i < LOCK_TRIES && rc; i++) {
		struct timespec ts = { 0, LOCK_PAUSE_MS * 1000000L };
		int e = try_create(path, op);
		struct holder h;

		if (!e) {
			rc = 0;
			break;
		}
		if (e != EEXIST) {
			repo_err(r, "cannot take %s: %s", path, strerror(e));
			break;
		}
		if (!read_holder(path, &h) && holder_gone(&h)) {
			repo_warn(r,
				  "warning: took over the lock of git carve "
				  "at %s (pid %ld), which ended without "
				  "giving it back\n",
				  h.op, h.pid);
			unlink(path);
			continue;
		}
		if (i + 1 == LOCK_TRIES) {
			repo_err(r, CARVE_LOCKED_MSG, *h.op ? h.op : "work",
				 h.pid, path);
			break;
		}
		nanosleep(&ts, NULL);
	}
	free(path);
	if (rc) {
		r->lock_depth = 0;
		return rc;
	}
	r->lock_taken++;
	test_point("lock:held");
	return rc;
}

void carve_unlock(struct repo *r)
{
	char *path;

	if (r->lock_depth <= 0)
		return;
	r->lock_depth--;
	if (r->lock_depth)
		return;
	path = carve_path(r, "lock");
	unlink(path);
	free(path);
	/* the state of git carve goes with its last file, as the ops leave it */
	rmdir(r->carve_dir);
}
