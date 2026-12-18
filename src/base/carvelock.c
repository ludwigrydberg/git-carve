// SPDX-License-Identifier: MIT
/* The lock that lets one operation of git carve run at a time. */
#include "base/carvelock.h"
#include "base/catfile.h"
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

/*
 * The holder written in the lock: "<pid> <host> <op> fcntl". fcntl says
 * the holder also holds an fcntl lock on the file, which the system gives
 * back when its process ends however it ends: a pid that another process
 * took over since cannot fool it. A line without it is from an older git
 * carve, whose process is looked for by its pid.
 */
struct holder {
	long pid;
	char host[256];
	char op[64];
	bool fcntl;
};

static void parse_holder(const char *s, struct holder *h)
{
	const char *p;
	char *end;
	size_t n;

	memset(h, 0, sizeof(*h));
	h->pid = strtol(s, &end, 10);
	p = end;
	if (end == s || *p++ != ' ')
		return;
	n = strcspn(p, " \n");
	snprintf(h->host, sizeof(h->host), "%.*s", (int)n, p);
	p += n;
	if (*p != ' ')
		return;
	p++;
	n = strcspn(p, " \n");
	snprintf(h->op, sizeof(h->op), "%.*s", (int)n, p);
	p += n;
	h->fcntl = !strncmp(p, " fcntl", 6);
}

/* The holder from fd, the file read from its start. */
static void read_holder(int fd, struct holder *h)
{
	char buf[400];
	ssize_t n = pread(fd, buf, sizeof(buf) - 1, 0);

	buf[n > 0 ? n : 0] = '\0';
	parse_holder(buf, h);
}

/* Whether an older holder's process is gone: on this host, and no such pid. */
static bool holder_gone(const struct holder *h)
{
	char host[256] = "";

	gethostname(host, sizeof(host) - 1);
	if (strcmp(h->host, host))
		return false;
	return kill((pid_t)h->pid, 0) && errno == ESRCH;
}

/*
 * Take the lock file path for op: 0 and *fdp holding it, EAGAIN when a
 * running git carve holds it (h says who), else an errno. A holder that
 * ended without giving it back is taken over, *was saying who it was.
 */
static int try_take(const char *path, const char *op, int *fdp,
		    struct holder *h, struct holder *was)
{
	struct flock fl = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
	char host[256] = "", line[400];
	struct stat a, b;
	int fd, n;

	memset(was, 0, sizeof(*was));
	fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0666);
	if (fd < 0)
		return errno;
	read_holder(fd, h);
	if (fcntl(fd, F_SETLK, &fl)) {
		int e = errno;

		close(fd);
		/* no locks here (some network file systems): its pid then */
		if (e != EAGAIN && e != EACCES)
			return h->pid && !holder_gone(h) ? EAGAIN : e;
		return EAGAIN;
	}
	/* the file it locked is still the lock, not one given back since */
	if (fstat(fd, &a) || stat(path, &b) || a.st_ino != b.st_ino ||
	    a.st_dev != b.st_dev) {
		close(fd);
		return EINTR;
	}
	/* an older git carve that still runs holds no fcntl lock */
	if (h->pid && !h->fcntl && !holder_gone(h)) {
		close(fd);
		return EAGAIN;
	}
	if (h->pid)
		*was = *h;
	gethostname(host, sizeof(host) - 1);
	n = snprintf(line, sizeof(line), "%ld %s %s fcntl\n", (long)getpid(),
		     *host ? host : "-", op);
	if (n < 0 || ftruncate(fd, 0) || pwrite(fd, line, (size_t)n, 0) != n) {
		close(fd);
		return EIO;
	}
	*fdp = fd;
	return 0;
}

int index_lock_mine(struct repo *r, const char *lock)
{
	char *note = carve_path(r, "index-lock");
	struct strbuf line = STRBUF_INIT;
	struct stat st;
	int rc = 0;

	if (stat(lock, &st)) {
		rc = repo_err(r, "cannot see %s: %s", lock, strerror(errno));
	} else {
		sb_addf(&line, "%llu %llu %lld %ld %lld %s\n",
			(unsigned long long)st.st_dev,
			(unsigned long long)st.st_ino, (long long)st.st_ctime,
			(long)ST_CTIME_NSEC(st), (long long)st.st_size, lock);
		if (write_file(note, line.buf, line.len))
			rc = repo_err(r, "cannot note %s", lock);
	}
	free(note);
	sb_release(&line);
	return rc;
}

void index_lock_done(struct repo *r)
{
	char *note = carve_path(r, "index-lock");

	unlink(note);
	free(note);
}

/*
 * The index.lock of a git carve that was killed while it held it (noted by
 * index_lock_mine), removed while it is still that file. The inode number
 * alone does not say that, as a file system may give it to the next new
 * file, a git's own lock. Its change time and size must match too.
 */
static void drop_dead_index_lock(struct repo *r)
{
	char *note = carve_path(r, "index-lock"), *end;
	struct strbuf s = STRBUF_INIT;
	unsigned long long dev, ino;
	long long ctime, size;
	struct stat st;
	const char *p;
	long ns;

	if (read_file(note, &s))
		goto out;
	sb_rtrim(&s);
	p = sb_str(&s);
	dev = strtoull(p, &end, 10);
	if (end == p || *end != ' ')
		goto out;
	p = end + 1;
	ino = strtoull(p, &end, 10);
	if (end == p || *end != ' ')
		goto out;
	p = end + 1;
	ctime = strtoll(p, &end, 10);
	if (end == p || *end != ' ')
		goto out;
	p = end + 1;
	ns = strtol(p, &end, 10);
	if (end == p || *end != ' ')
		goto out;
	p = end + 1;
	size = strtoll(p, &end, 10);
	if (end == p || *end != ' ')
		goto out;
	p = end + 1;
	if (!stat(p, &st) && (unsigned long long)st.st_dev == dev &&
	    (unsigned long long)st.st_ino == ino &&
	    (long long)st.st_ctime == ctime && (long)ST_CTIME_NSEC(st) == ns &&
	    (long long)st.st_size == size && !unlink(p))
		repo_warn(r, "warning: removed %s, which it left\n", p);
out:
	unlink(note);
	free(note);
	sb_release(&s);
}

static const char *expect_broken(struct repo *r);

int carve_lock(struct repo *r, const char *op)
{
	const char *why;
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
		struct holder h, was;
		int e = try_take(path, op, &r->lock_fd, &h, &was);

		if (!e) {
			if (was.pid)
				repo_warn(r,
					  "warning: took over the lock of git "
					  "carve at %s (pid %ld), which ended "
					  "without giving it back\n",
					  was.op, was.pid);
			if (was.pid)
				drop_dead_index_lock(r);
			rc = 0;
			break;
		}
		if (e == EINTR) {
			/* given back meanwhile: the new one, at once */
			i--;
			continue;
		}
		if (e != EAGAIN) {
			repo_err(r, "cannot take %s: %s", path, strerror(e));
			break;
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
	why = expect_broken(r);
	repo_expect(r, NULL, NULL, NULL);
	if (why) {
		carve_unlock(r);
		rc = repo_err(r, "%s", why);
	}
	return rc;
}

/* What is no longer as repo_expect said, or NULL. */
static const char *expect_broken(struct repo *r)
{
	const char *why = NULL;
	bool known;
	char *now;

	if (r->expect_head) {
		now = repo_rev(r, "HEAD");
		if (!now || strcmp(now, r->expect_head))
			why = STALE_HEAD_MSG;
		free(now);
	}
	if (!why && r->expect_branch) {
		now = repo_head_branch(r, &known);
		if (known && strcmp(now ? now : "", r->expect_branch))
			why = BRANCH_CHANGED_MSG;
		free(now);
	}
	if (!why && r->expect_index) {
		now = repo_index_mark(r);
		if (!now || strcmp(now, r->expect_index))
			why = INDEX_CHANGED_Q_MSG;
		free(now);
	}
	return why;
}

static void set_or_clear(char **at, const char *s)
{
	free(*at);
	*at = s ? xstrdup(s) : NULL;
}

static void expect_release(struct repo *r)
{
	set_or_clear(&r->expect_head, NULL);
	set_or_clear(&r->expect_branch, NULL);
	set_or_clear(&r->expect_index, NULL);
}

char *repo_index_mark(struct repo *r)
{
	char *stamp = repo_index_stamp(r), *path;
	struct strbuf sb = STRBUF_INIT;
	struct stat st;

	if (stamp)
		return stamp;
	path = repo_index_path(r);
	if (path && !stat(path, &st))
		sb_addf(&sb, "file:%llu.%llu.%lld.%ld.%lld.%ld-%lld",
			(unsigned long long)st.st_ino,
			(unsigned long long)st.st_dev, (long long)st.st_mtime,
			(long)ST_MTIME_NSEC(st), (long long)st.st_ctime,
			(long)ST_CTIME_NSEC(st), (long long)st.st_size);
	free(path);
	return sb.len ? sb_detach(&sb) : NULL;
}

void repo_expect(struct repo *r, const char *oid, const char *branch,
		 const char *index)
{
	set_or_clear(&r->expect_head, oid);
	set_or_clear(&r->expect_branch, branch);
	set_or_clear(&r->expect_index, index);
	if (oid || branch || index)
		repo_on_release(r, expect_release);
}

void carve_unlock(struct repo *r)
{
	char *path;

	if (r->lock_depth <= 0)
		return;
	r->lock_depth--;
	if (r->lock_depth)
		return;
	/*
	 * Removed before its fcntl lock is given back: one that waits for it
	 * then finds it is no longer the lock (try_take) and takes the next.
	 */
	path = carve_path(r, "lock");
	unlink(path);
	free(path);
	close(r->lock_fd);
	r->lock_fd = -1;
	/* the state of git carve goes with its last file, as the ops leave it */
	rmdir(r->carve_dir);
}
