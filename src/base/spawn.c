// SPDX-License-Identifier: MIT
#include "base/spawn.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static char **build_env(const char *const *extra)
{
	size_t n = 0, m = 0, i, j, k = 0;
	char **env;

	while (environ[n])
		n++;
	while (extra && extra[m])
		m++;
	env = xcalloc(n + m + 1, sizeof(*env));
	for (i = 0; i < n; i++) {
		const char *eq = strchr(environ[i], '=');
		bool overridden = false;
		size_t kl;

		kl = eq ? (size_t)(eq - environ[i]) + 1 : 0;

		for (j = 0; kl && j < m; j++)
			if (!strncmp(environ[i], extra[j], kl))
				overridden = true;
		if (!overridden)
			env[k++] = environ[i];
	}
	for (j = 0; j < m; j++)
		env[k++] = (char *)extra[j];
	env[k] = NULL;
	return env;
}

static void set_nonblock(int fd)
{
	int fl = fcntl(fd, F_GETFL);

	if (fl >= 0)
		fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

static void close_pair(int p[2])
{
	if (p[0] >= 0)
		close(p[0]);
	if (p[1] >= 0)
		close(p[1]);
}

/* Milliseconds since t0. */
static long elapsed_ms(const struct timespec *t0)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (t.tv_sec - t0->tv_sec) * 1000 +
	       (t.tv_nsec - t0->tv_nsec) / 1000000;
}

/* What one read() of a child takes at most when nothing keeps it. */
#define PIECE 65536

/*
 * One read of the child's fd into the buffer that keeps it (out for the
 * output fd, errb for the errors), or into buf (PIECE bytes) when none
 * does. A buffer starts at 4 KiB, as most gits print a few lines. The
 * lines of the output read are added to *lines if not NULL.
 */
static ssize_t read_child(int fd, int out_fd, struct strbuf *out,
			  struct strbuf *errb, char *buf, size_t *lines)
{
	struct strbuf *into = fd == out_fd ? out : errb;
	size_t had = into ? into->len : 0;
	ssize_t n;

	n = into ? sb_read(fd, into, 4096) : read(fd, buf, PIECE);
	if (n > 0 && lines && fd == out_fd)
		*lines += count_lines(into ? into->buf + had : buf, (size_t)n);
	return n;
}

/*
 * Feed the child its input and collect its output until both pipes close,
 * a key stops it (o->lim.cancel_on_tty) or it prints too much
 * (o->lim.max_lines). Then it is killed. The caller closes what is still
 * open.
 */
static enum run_stop exchange(pid_t pid, const struct run_opts *o, int pout[2],
			      int perr[2], int pin[2], const char *in,
			      size_t inleft, struct strbuf *out,
			      struct strbuf *errb)
{
	bool watch = o->lim.cancel_on_tty, armed = false;
	size_t lines = 0, got = 0, reported = 0;
	enum run_stop stop = RUN_DONE;
	struct pollfd fds[4];
	struct timespec t0;
	char buf[PIECE];

	/*
	 * the buffer of the errors before that of the output, so that it
	 * never comes to lie behind the output's by chance and keep it from
	 * growing in place
	 */
	if (errb)
		sb_reserve(errb, 1023);
	clock_gettime(CLOCK_MONOTONIC, &t0);
	for (;;) {
		int nf = 0, i, prc;

		if (pout[0] >= 0)
			fds[nf++] = (struct pollfd){ .fd = pout[0],
						     .events = POLLIN };
		if (perr[0] >= 0)
			fds[nf++] = (struct pollfd){ .fd = perr[0],
						     .events = POLLIN };
		if (pin[1] >= 0)
			fds[nf++] = (struct pollfd){ .fd = pin[1],
						     .events = POLLOUT };
		if (!nf)
			break;
		/*
		 * A key on the terminal stops a slow load, if key_stops
		 * says so, and stays there to be read. Keys typed ahead do
		 * not stop a quick one.
		 */
		if (watch && !armed)
			armed = elapsed_ms(&t0) >= 300;
		if (watch && armed)
			fds[nf++] = (struct pollfd){ .fd = STDIN_FILENO,
						     .events = POLLIN };
		prc = poll(fds, (nfds_t)nf,
			   o->lim.progress || (watch && !armed) ? 300 : -1);
		if (prc < 0) {
			/*
			 * Ctrl-Z, whose handler of the TUI lets the git go on
			 * (term.c)
			 */
			if (errno == EINTR)
				continue;
			break;
		}
		if (!prc) {
			/*
			 * a slow git reports progress even before a
			 * megabyte came
			 */
			if (o->lim.progress)
				o->lim.progress(o->lim.progress_ctx, got);
			continue;
		}
		for (i = 0; i < nf; i++) {
			ssize_t n;

			if (!fds[i].revents)
				continue;
			if (fds[i].fd == STDIN_FILENO && watch) {
				/* a key that does not stop it waits for it */
				if (o->lim.key_stops && !o->lim.key_stops()) {
					watch = false;
					continue;
				}
				stop = RUN_CANCELLED;
				break;
			}
			if (fds[i].fd == pin[1]) {
				n = write(pin[1], in, inleft);
				if (n < 0 &&
				    (errno == EAGAIN || errno == EINTR))
					continue;
				if (n > 0) {
					in += n;
					inleft -= (size_t)n;
				}
				if (n < 0 || !inleft) {
					close(pin[1]);
					pin[1] = -1;
				}
				continue;
			}
			n = read_child(fds[i].fd, pout[0], out, errb, buf,
				       o->lim.max_lines ? &lines : NULL);
			if (n < 0 && (errno == EAGAIN || errno == EINTR))
				continue;
			if (n <= 0) {
				close(fds[i].fd);
				if (fds[i].fd == pout[0])
					pout[0] = -1;
				else
					perr[0] = -1;
				continue;
			}
			if (fds[i].fd == pout[0]) {
				got += (size_t)n;
				if (o->lim.max_lines &&
				    lines > o->lim.max_lines)
					stop = RUN_LIMIT;
			}
		}
		if (stop != RUN_DONE) {
			/* git removes its lock files on SIGTERM, not SIGKILL */
			kill(pid, SIGTERM);
			break;
		}
		/* every megabyte */
		if (o->lim.progress && got - reported >= (1 << 20)) {
			reported = got;
			o->lim.progress(o->lim.progress_ctx, got);
		}
	}
	return stop;
}

/* Microseconds on a monotonic clock, for the trace. */
static long long now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/*
 * GIT_CARVE_TRACE=<file>: one line per process spawned, its time in ms
 * ("bg" for the background scan) and its arguments (newlines as \n).
 */
static void trace(const char *const *argv, long long t0)
{
	const char *file = getenv("GIT_CARVE_TRACE");
	struct strbuf l = STRBUF_INIT;
	const char *p;
	size_t i;
	FILE *f;

	if (!file || !*file)
		return;
	if (t0 >= 0)
		sb_addf(&l, "%.1fms", (double)(now_us() - t0) / 1000.0);
	else
		sb_adds(&l, "bg");
	for (i = 0; argv[i]; i++) {
		sb_add(&l, " ", 1);
		for (p = argv[i]; *p; p++)
			if (*p == '\n')
				sb_adds(&l, "\\n");
			else
				sb_add(&l, p, 1);
	}
	f = fopen(file, "a");
	if (f) {
		fprintf(f, "%s\n", l.buf);
		fclose(f);
	}
	sb_release(&l);
}

static void write_all(int fd, const char *p, size_t n)
{
	while (n) {
		ssize_t k = write(fd, p, n);

		if (k < 0 && errno == EINTR)
			continue;
		if (k <= 0)
			return;
		p += k;
		n -= (size_t)k;
	}
}

/* How much of the end of a terminal child's stderr is kept. */
#define TEE_KEEP ((size_t)65536)

/*
 * A child on the terminal with its stderr on fd. Copy that to our stderr
 * and keep its end in errb, until EOF or until the child is gone, since
 * what it started may keep the pipe open. True when it reaped the child.
 */
static bool tee_err(pid_t pid, int fd, struct strbuf *errb, int *status)
{
	bool reaped = false;
	char buf[4096];

	for (;;) {
		struct pollfd p = { .fd = fd, .events = POLLIN };
		int n = poll(&p, 1, reaped ? 0 : 200);
		ssize_t k;

		if (n < 0 && errno == EINTR)
			continue;
		if (n > 0) {
			k = read(fd, buf, sizeof(buf));
			if (k < 0 && errno == EINTR)
				continue;
			if (k <= 0)
				break;
			write_all(STDERR_FILENO, buf, (size_t)k);
			sb_add(errb, buf, (size_t)k);
			if (errb->len > 2 * TEE_KEEP) {
				memmove(errb->buf,
					errb->buf + errb->len - TEE_KEEP,
					TEE_KEEP);
				errb->len = TEE_KEEP;
				errb->buf[errb->len] = '\0';
			}
			continue;
		}
		if (n < 0 || reaped)
			break;
		/*
		 * after a while without output, check whether it is gone,
		 * and then read what is left and stop
		 */
		if (waitpid(pid, status, WNOHANG) == pid)
			reaped = true;
	}
	return reaped;
}

bool git_in_path(void)
{
	const char *p = getenv("PATH");
	struct strbuf f = STRBUF_INIT;
	bool found = false;

	/* what execvp searches without PATH */
	if (!p)
		p = "/usr/bin:/bin";
	while (!found) {
		const char *colon = strchr(p, ':');
		size_t n = colon ? (size_t)(colon - p) : strlen(p);

		sb_reset(&f);
		/* an empty entry is the current directory */
		if (n)
			sb_add(&f, p, n);
		else
			sb_adds(&f, ".");
		sb_adds(&f, "/git");
		found = !access(f.buf, X_OK);
		if (!colon)
			break;
		p = colon + 1;
	}
	sb_release(&f);
	return found;
}

/*
 * posix_spawnp, with SIGTSTP blocked in a child off the terminal. A Ctrl-Z
 * reaches our whole process group, and a child stopped between its vfork
 * and its exec would hold us in posix_spawn, where the handler of the TUI
 * cannot let it go on (term.c).
 */
static int spawnp(pid_t *pid, const char *file,
		  const posix_spawn_file_actions_t *fa, bool tty,
		  const char *const *argv, char *const *env)
{
	posix_spawnattr_t at;
	sigset_t m;
	int rc;

	posix_spawnattr_init(&at);
	sigprocmask(SIG_BLOCK, NULL, &m);
	sigaddset(&m, SIGTSTP);
	posix_spawnattr_setsigmask(&at, &m);
	posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSIGMASK);
	rc = posix_spawnp(pid, file, fa, tty ? NULL : &at, (char *const *)argv,
			  env);
	posix_spawnattr_destroy(&at);
	return rc;
}

static int spawn_wait(const char *const *argv, const struct run_opts *o,
		      struct strbuf *out, struct strbuf *errb, long long t0)
{
	int pin[2] = { -1, -1 }, pout[2] = { -1, -1 }, perr[2] = { -1, -1 };
	static const struct run_opts none;
	posix_spawn_file_actions_t fa;
	bool reaped = false;
	int status, rc;
	const char *in;
	size_t inleft;
	char **env;
	pid_t pid;

	if (!o)
		o = &none;
	in = o->in;
	inleft = o->in ? o->inlen : 0;

	posix_spawn_file_actions_init(&fa);
	if (!o->tty) {
		if (pipe(pout) || pipe(perr) || (o->in && pipe(pin))) {
			close_pair(pout);
			close_pair(perr);
			close_pair(pin);
			posix_spawn_file_actions_destroy(&fa);
			return -1;
		}
		if (o->in) {
			posix_spawn_file_actions_adddup2(&fa, pin[0], 0);
			posix_spawn_file_actions_addclose(&fa, pin[1]);
		} else {
			posix_spawn_file_actions_addopen(&fa, 0, "/dev/null",
							 O_RDONLY, 0);
		}
		posix_spawn_file_actions_adddup2(&fa, pout[1], 1);
		posix_spawn_file_actions_adddup2(&fa, perr[1], 2);
		posix_spawn_file_actions_addclose(&fa, pout[0]);
		posix_spawn_file_actions_addclose(&fa, perr[0]);
	} else if (errb) {
		/* stderr goes through us to the terminal, and is kept */
		if (pipe(perr)) {
			posix_spawn_file_actions_destroy(&fa);
			return -1;
		}
		posix_spawn_file_actions_adddup2(&fa, perr[1], 2);
		posix_spawn_file_actions_addclose(&fa, perr[0]);
	}

	env = build_env(o->env);
	rc = spawnp(&pid, argv[0], &fa, o->tty, argv, env);
	free(env);
	posix_spawn_file_actions_destroy(&fa);
	if (rc) {
		close_pair(pout);
		close_pair(perr);
		close_pair(pin);
		if (errb)
			sb_addf(errb, "cannot run %s: %s\n", argv[0],
				strerror(rc));
		return -1;
	}

	if (o->lim.stopped)
		*o->lim.stopped = RUN_DONE;
	if (!o->tty) {
		enum run_stop stop;

		close(pout[1]);
		close(perr[1]);
		pout[1] = perr[1] = -1;
		if (o->in) {
			close(pin[0]);
			pin[0] = -1;
			set_nonblock(pin[1]);
			if (!inleft) {
				close(pin[1]);
				pin[1] = -1;
			}
		}
		stop = exchange(pid, o, pout, perr, pin, in, inleft, out, errb);
		/* after a poll error, do not leak what is still open */
		if (pout[0] >= 0)
			close(pout[0]);
		if (perr[0] >= 0)
			close(perr[0]);
		if (pin[1] >= 0)
			close(pin[1]);
		if (o->lim.stopped)
			*o->lim.stopped = stop;
	} else if (errb) {
		close(perr[1]);
		perr[1] = -1;
		if (tee_err(pid, perr[0], errb, &status))
			reaped = true;
		close(perr[0]);
	}

	while (!reaped && waitpid(pid, &status, 0) < 0)
		if (errno != EINTR)
			return -1;
	trace(argv, t0);
	if (out && !out->buf)
		sb_add(out, "", 0);
	if (WIFEXITED(status))
		return WEXITSTATUS(status);
	if (WIFSIGNALED(status))
		return 128 + WTERMSIG(status);
	return -1;
}

int run_cmd(const char *const *argv, const struct run_opts *o,
	    struct strbuf *out, struct strbuf *errb)
{
	return spawn_wait(argv, o, out, errb, now_us());
}

int run_git(const struct argv *args, const struct run_opts *o,
	    struct strbuf *out, struct strbuf *errb)
{
	struct argv a = ARGV_INIT;
	size_t i;
	int rc;

	argv_push(&a, "git");
	for (i = 0; i < args->n; i++)
		argv_push(&a, args->v[i]);
	rc = run_cmd((const char *const *)a.v, o, out, errb);
	argv_clear(&a);
	return rc;
}

int bg_start(struct bg_proc *bp, const struct argv *args)
{
	posix_spawn_file_actions_t fa;
	struct argv a = ARGV_INIT;
	int p[2], rc;
	size_t i;

	bg_stop(bp);
	if (pipe(p))
		return -1;
	argv_push(&a, "git");
	for (i = 0; i < args->n; i++)
		argv_push(&a, args->v[i]);
	posix_spawn_file_actions_init(&fa);
	posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
	posix_spawn_file_actions_adddup2(&fa, p[1], 1);
	posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
	posix_spawn_file_actions_addclose(&fa, p[0]);
	rc = spawnp(&bp->pid, "git", &fa, false, (const char *const *)a.v,
		    environ);
	trace((const char *const *)a.v, -1);
	posix_spawn_file_actions_destroy(&fa);
	argv_clear(&a);
	close(p[1]);
	if (rc) {
		close(p[0]);
		bp->pid = 0;
		return -1;
	}
	bp->fd = p[0];
	set_nonblock(bp->fd);
	sb_reset(&bp->out);
	bp->status = -1;
	return 0;
}

int bg_pump(struct bg_proc *bp)
{
	char buf[65536];
	ssize_t n;
	int st;

	if (bp->pid <= 0)
		return -1;
	while (bp->fd >= 0) {
		n = read(bp->fd, buf, sizeof(buf));
		if (n > 0) {
			sb_add(&bp->out, buf, (size_t)n);
			continue;
		}
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0 && errno == EAGAIN)
			return 0;
		close(bp->fd); /* EOF or error */
		bp->fd = -1;
	}
	if (waitpid(bp->pid, &st, 0) < 0)
		return -1;
	bp->status = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
	bp->pid = 0;
	return 1;
}

void bg_stop(struct bg_proc *bp)
{
	if (bp->pid > 0) {
		kill(bp->pid, SIGTERM);
		/* a git stopped by Ctrl-Z gets the SIGTERM once it goes on */
		kill(0, SIGCONT);
		while (waitpid(bp->pid, NULL, 0) < 0 && errno == EINTR)
			;
	}
	if (bp->pid > 0 && bp->fd >= 0)
		close(bp->fd);
	bp->pid = 0;
	bp->fd = -1;
	sb_release(&bp->out);
}

int bg_wait(struct bg_proc *bp)
{
	struct pollfd pfd = { .events = POLLIN };
	int rc;

	while (!(rc = bg_pump(bp))) {
		pfd.fd = bp->fd;
		poll(&pfd, 1, -1);
	}
	return rc;
}

int spawn_pipes(const char *const *argv, pid_t *pid, int *in, int *out)
{
	posix_spawn_file_actions_t fa;
	int pin[2], pout[2], rc;

	if (pipe(pin))
		return -1;
	if (pipe(pout)) {
		close(pin[0]);
		close(pin[1]);
		return -1;
	}
	posix_spawn_file_actions_init(&fa);
	posix_spawn_file_actions_adddup2(&fa, pin[0], 0);
	posix_spawn_file_actions_adddup2(&fa, pout[1], 1);
	posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
	posix_spawn_file_actions_addclose(&fa, pin[1]);
	posix_spawn_file_actions_addclose(&fa, pout[0]);
	rc = spawnp(pid, argv[0], &fa, false, argv, environ);
	posix_spawn_file_actions_destroy(&fa);
	trace(argv, -1);
	close(pin[0]);
	close(pout[1]);
	if (rc) {
		close(pin[1]);
		close(pout[0]);
		*pid = 0;
		return -1;
	}
	*in = pin[1];
	*out = pout[0];
	/* not for the other children (an editor would keep it alive) */
	fcntl(*in, F_SETFD, FD_CLOEXEC);
	fcntl(*out, F_SETFD, FD_CLOEXEC);
	return 0;
}
