// SPDX-License-Identifier: MIT
#include "base/catfile.h"
#include "base/spawn.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int read_blob(struct repo *r, const char *oid, struct strbuf *out)
{
	size_t was = out->len;
	char type[16];

	/* through the running cat-file */
	if (repo_cat(r, oid, out, type) || strcmp(type, "blob")) {
		out->len = was;
		if (out->buf)
			out->buf[was] = '\0';
		return repo_err(r, "%s is no blob", oid);
	}
	return 0;
}

/*
 * A git cat-file running alongside us, --batch-check for repo_rev and
 * --batch for repo_cat.
 */
struct cat_worker {
	pid_t pid;
	int in, out;	   /* our ends of its stdin, stdout */
	struct strbuf buf; /* read, from pos on not consumed yet */
	size_t pos;
};

struct cat_workers {
	struct cat_worker check, cat;
};

/* Start git cat-file <mode> with pipes both ways, unless it runs. */
static int worker_start(struct cat_worker *w, const char *mode)
{
	const char *argv[] = { "git", "cat-file", mode, NULL };

	if (w->pid > 0)
		return 0;
	if (spawn_pipes(argv, &w->pid, &w->in, &w->out))
		return -1;
	sb_reset(&w->buf);
	w->pos = 0;
	return 0;
}

static void worker_stop(struct cat_worker *w)
{
	if (w->pid <= 0)
		return;
	close(w->in);
	close(w->out);
	while (waitpid(w->pid, NULL, 0) < 0 && errno == EINTR)
		;
	w->pid = 0;
	sb_release(&w->buf);
	w->pos = 0;
}

pid_t repo_cat_check_pid(struct repo *r)
{
	return r->cf ? r->cf->check.pid : 0;
}

static void workers_release(struct repo *r)
{
	if (!r->cf)
		return;
	worker_stop(&r->cf->check);
	worker_stop(&r->cf->cat);
	free(r->cf);
	r->cf = NULL;
}

static struct cat_workers *workers(struct repo *r)
{
	if (!r->cf) {
		r->cf = xcalloc(1, sizeof(*r->cf));
		repo_on_release(r, workers_release);
	}
	return r->cf;
}

/* What is read and not consumed yet, and how much of it. */
static const char *worker_data(const struct cat_worker *w)
{
	return sb_str(&w->buf) + w->pos;
}

static size_t worker_have(const struct cat_worker *w)
{
	return w->buf.len - w->pos;
}

/*
 * Read until n bytes wait unconsumed, straight into buf. Only a full
 * buffer makes room: the bytes consumed move out of the way, or with none
 * the buffer grows, which then happens only for an answer longer than it.
 * How far git got ahead does not change what is copied. Returns -1 when
 * the worker is gone.
 */
static int worker_fill(struct cat_worker *w, size_t n)
{
	const size_t chunk = 65536;

	while (worker_have(w) < n) {
		size_t want = n - worker_have(w) > chunk ? n - worker_have(w) :
							   chunk;
		bool full = w->buf.len + 1 >= w->buf.alloc;
		ssize_t got;

		if (full && w->pos) {
			memmove(w->buf.buf, w->buf.buf + w->pos,
				worker_have(w));
			sb_setlen(&w->buf, worker_have(w));
			w->pos = 0;
		} else if (full) {
			sb_reserve(&w->buf, want);
		}
		got = read(w->out, w->buf.buf + w->buf.len,
			   w->buf.alloc - w->buf.len - 1);
		if (got < 0 && errno == EINTR)
			continue;
		if (got <= 0)
			return -1;
		w->buf.len += (size_t)got;
		w->buf.buf[w->buf.len] = '\0';
	}
	return 0;
}

/* Take the next n bytes of buf into out (if not NULL). */
static void worker_take(struct cat_worker *w, size_t n, struct strbuf *out)
{
	if (out)
		sb_add(out, worker_data(w), n);
	w->pos += n;
	if (w->pos == w->buf.len) {
		sb_setlen(&w->buf, 0);
		w->pos = 0;
	}
}

/* Ask for rev on a line, and put the first line of the answer into line. */
static int worker_ask(struct cat_worker *w, const char *mode, const char *rev,
		      struct strbuf *line)
{
	struct strbuf q = STRBUF_INIT;
	size_t off = 0;
	const char *p;
	int tries;

	/* one restart if the worker went away (killed, git upgraded) */
	for (tries = 0; tries < 2; tries++) {
		if (worker_start(w, mode))
			return -1;
		sb_reset(&q);
		sb_addf(&q, "%s\n", rev);
		for (off = 0; off < q.len;) {
			ssize_t n = write(w->in, q.buf + off, q.len - off);

			if (n < 0 && errno == EINTR)
				continue;
			if (n <= 0)
				break;
			off += (size_t)n;
		}
		if (off < q.len) {
			worker_stop(w);
			continue;
		}
		while (!(p = memchr(worker_data(w), '\n', worker_have(w))))
			if (worker_fill(w, worker_have(w) + 1))
				break;
		if (!p) {
			worker_stop(w);
			continue;
		}
		worker_take(w, (size_t)(p - worker_data(w)), line);
		worker_take(w, 1, NULL);
		sb_release(&q);
		return 0;
	}
	sb_release(&q);
	return -1;
}

/*
 * What a cat-file started earlier still answers right. That excludes an
 * index entry (":path"), since it reads the index once, anything that
 * depends on the configuration ("@{upstream}"), read once too, or on the
 * reflogs ("@{1}"), and a newline.
 */
static bool worker_can(const char *rev)
{
	return *rev && *rev != ':' && !strstr(rev, "@{") && !strchr(rev, '\n');
}

char *repo_rev(struct repo *r, const char *rev)
{
	struct strbuf l = STRBUF_INIT;
	char *oid = NULL;
	const char *sp;

	if (!worker_can(rev))
		return git_line(r, "rev-parse", "-q", "--verify", rev, NULL);
	/* "<oid> <type> <size>", or "<rev> missing" / "ambiguous" */
	if (!worker_ask(&workers(r)->check, "--batch-check", rev, &l) &&
	    (sp = strchr(sb_str(&l), ' ')) && strcmp(sp, " missing") &&
	    strcmp(sp, " ambiguous"))
		oid = xstrndup(l.buf, (size_t)(sp - l.buf));
	sb_release(&l);
	return oid;
}

char *repo_tree(struct repo *r, const char *rev)
{
	struct strbuf spec = STRBUF_INIT;
	char *t;

	sb_addf(&spec, "%s^{tree}", rev);
	t = repo_rev(r, spec.buf);
	sb_release(&spec);
	return t;
}

/* A cat-file --batch header "<oid> <type> <size>": its type and size. */
static int batch_header(const char *h, char type[16], long *size)
{
	const char *t = strchr(h, ' '), *end;

	if (!t)
		return -1;
	t++;
	end = strchr(t, ' ');
	if (!end || end - t > 15)
		return -1;
	memcpy(type, t, (size_t)(end - t));
	type[end - t] = '\0';
	return parse_long(end + 1, NULL, size);
}

long repo_size(struct repo *r, const char *rev)
{
	struct strbuf l = STRBUF_INIT;
	long n = -1;
	char t[16];
	char *s;

	if (!worker_can(rev)) {
		s = git_line(r, "cat-file", "-s", rev, NULL);
		n = number_or(s, -1);
		free(s);
		sb_reset(&r->err);
		return n;
	}
	if (!worker_ask(&workers(r)->check, "--batch-check", rev, &l) &&
	    batch_header(sb_str(&l), t, &n))
		n = -1;
	sb_release(&l);
	return n;
}

int repo_rev_status(struct repo *r, const char *rev)
{
	char *oid = repo_rev(r, rev);

	free(oid);
	return oid ? 0 : 1;
}

int repo_cat(struct repo *r, const char *rev, struct strbuf *out, char *type)
{
	char t[16]; /* commit, tree, blob, tag */
	long size;
	struct cat_worker *w = &workers(r)->cat;
	struct strbuf l = STRBUF_INIT;
	int rc = -1;

	if (!worker_can(rev)) {
		/* an index entry goes through git itself */
		char *oid =
			git_line(r, "rev-parse", "-q", "--verify", rev, NULL);

		if (oid)
			rc = repo_cat(r, oid, out, type);
		free(oid);
		return rc;
	}
	/* the header, then the content and a newline */
	if (worker_ask(w, "--batch", rev, &l) ||
	    batch_header(sb_str(&l), t, &size))
		goto out;
	if (worker_fill(w, (size_t)size + 1)) {
		worker_stop(w);
		goto out;
	}
	worker_take(w, (size_t)size, out);
	worker_take(w, 1, NULL);
	if (type)
		snprintf(type, 16, "%s", t);
	rc = 0;
out:
	sb_release(&l);
	return rc;
}

/*
 * Requests in one batch. Their lines fit in the pipe to cat-file, and the
 * write never waits for cat-file while it waits for us to read.
 */
#define CAT_BATCH 64

/* Send the requests of oids [from, to) on their lines. */
static int cat_send(struct cat_worker *w, char *const *oids, size_t from,
		    size_t to)
{
	struct strbuf q = STRBUF_INIT;
	size_t off, i;
	int rc;

	for (i = from; i < to; i++)
		sb_addf(&q, "%s\n", oids[i]);
	for (off = 0; off < q.len;) {
		ssize_t got = write(w->in, q.buf + off, q.len - off);

		if (got < 0 && errno == EINTR)
			continue;
		if (got <= 0)
			break;
		off += (size_t)got;
	}
	rc = off == q.len ? 0 : -1;
	sb_release(&q);
	return rc;
}

/*
 * Read the answer to one request, with the object's content in *data, or
 * NULL when there is none. *used is how much of the buffer it takes.
 */
static int cat_answer(struct cat_worker *w, const char **data, size_t *len,
		      size_t *used)
{
	const char *nl;
	char type[16];
	long size;
	size_t hl;

	while (!(nl = memchr(worker_data(w), '\n', worker_have(w))))
		if (worker_fill(w, worker_have(w) + 1))
			return -1;
	hl = (size_t)(nl - worker_data(w));
	*data = NULL;
	*len = 0;
	*used = hl + 1;
	/* "<name> missing" and the like have no content */
	if (batch_header(worker_data(w), type, &size))
		return 0;
	if (worker_fill(w, hl + 1 + (size_t)size + 1))
		return -1;
	*data = worker_data(w) + hl + 1;
	*len = (size_t)size;
	*used += (size_t)size + 1;
	return 0;
}

int repo_cat_each(struct repo *r, char *const *oids, size_t n,
		  bool (*fn)(void *ctx, size_t i, const char *data, size_t len),
		  void *ctx)
{
	struct cat_worker *w = &workers(r)->cat;
	bool go = true;
	size_t i, k;

	for (i = 0; go && i < n; i += CAT_BATCH) {
		size_t to = i + CAT_BATCH < n ? i + CAT_BATCH : n;

		if (worker_start(w, "--batch") || cat_send(w, oids, i, to)) {
			worker_stop(w);
			return -1;
		}
		/* every answer is read, also after fn said stop */
		for (k = i; k < to; k++) {
			const char *data;
			size_t len, used;

			if (cat_answer(w, &data, &len, &used)) {
				worker_stop(w);
				return -1;
			}
			if (go)
				go = fn(ctx, k, data, len);
			worker_take(w, used, NULL);
		}
	}
	return 0;
}
