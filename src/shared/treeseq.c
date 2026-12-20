// SPDX-License-Identifier: MIT
/* The commits of a rebase -i made on trees (treeseq.h). */
#include "shared/treeseq.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "base/gitver.h"
#include "base/spawn.h"
#include "base/util.h"
#include "shared/message.h"
#include "shared/rewrite.h"

/* A git merge-tree --stdin, asked one merge at a time. */
struct merger {
	pid_t pid;
	int in, out;
	struct strbuf buf;
};

static void merger_stop(struct merger *m)
{
	if (m->pid <= 0)
		return;
	close(m->in);
	close(m->out);
	while (waitpid(m->pid, NULL, 0) < 0 && errno == EINTR)
		;
	m->pid = 0;
}

/* Read until buf has n NUL-ended fields. Returns -1 when git is gone. */
static int merger_fields(struct merger *m, int n)
{
	char chunk[4096];

	for (;;) {
		const char *p = sb_str(&m->buf), *end = p + m->buf.len;
		int have = 0;
		ssize_t got;

		while (p && p < end && have < n) {
			p = memchr(p, '\0', (size_t)(end - p));
			if (p) {
				have++;
				p++;
			}
		}
		if (have >= n)
			return 0;
		got = read(m->out, chunk, sizeof(chunk));
		if (got < 0 && errno == EINTR)
			continue;
		if (got <= 0)
			return -1;
		sb_add(&m->buf, chunk, (size_t)got);
	}
}

/*
 * The merge of the change from base to theirs into ours, into out.
 * Returns 1 on a conflict.
 */
static int merge_trees(struct repo *r, struct merger *m, const char *base,
		       const char *ours, const char *theirs, struct strbuf *out)
{
	const char *argv[] = { "git",	       "merge-tree",	"--stdin", "-z",
			       "--write-tree", "--no-messages", NULL };
	struct strbuf q = STRBUF_INIT;
	int rc = -1;
	size_t off;

	/*
	 * else git merge-tree --stdin would wait for us for good. Only
	 * the rebase does it then. A series that needs no merge (only new
	 * messages) goes on any git.
	 */
	if (!git_can(r, GIT_MERGE_TREE_STREAM))
		return 1;
	if (m->pid <= 0 && spawn_pipes(argv, &m->pid, &m->in, &m->out))
		return repo_err(r, "cannot start git merge-tree");
	sb_addf(&q, "%s -- %s %s\n", base, ours, theirs);
	for (off = 0; off < q.len;) {
		ssize_t n = write(m->in, sb_str(&q) + off, q.len - off);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			goto gone;
		off += (size_t)n;
	}
	/* clean: "1", the tree, and an empty field for no conflicts */
	sb_reset(&m->buf);
	if (merger_fields(m, 1))
		goto gone;
	if (strcmp(sb_str(&m->buf), "1")) {
		/* its conflict, the rebase stops on it */
		merger_stop(m);
		rc = 1;
		goto out;
	}
	if (merger_fields(m, 3))
		goto gone;
	sb_reset(out);
	sb_adds(out, sb_str(&m->buf) + 2);
	rc = 0;
	goto out;
gone:
	merger_stop(m);
	repo_err(r, "git merge-tree failed");
out:
	sb_release(&q);
	return rc;
}

/* The commit being made: written once the next one needs its id. */
struct open_commit {
	bool open;
	struct strbuf author, msg, parent, tree, ptree;
};

/* What tseq_run has made so far. */
struct seq {
	struct strbuf cur;  /* the commit so far: an id or a mark */
	struct strbuf tree; /* its tree */
	struct open_commit c;
	struct strbuf stream; /* for git fast-import */
	/* where the committer goes in stream, asked once all went well */
	size_t *who, nwho, awho;
	int marks;
};

/* The open commit into the stream for git fast-import, as mark :N. */
static void seq_flush(struct seq *q)
{
	if (!q->c.open)
		return;
	q->marks++;
	sb_addf(&q->stream,
		"commit " TSEQ_REF "\nmark :%d\nauthor %s\ncommitter ",
		q->marks, sb_str(&q->c.author));
	ALLOC_GROW(q->who, q->nwho + 1, q->awho);
	q->who[q->nwho++] = q->stream.len;
	sb_addf(&q->stream, "\ndata %zu\n", q->c.msg.len);
	sb_add(&q->stream, sb_str(&q->c.msg), q->c.msg.len);
	sb_addf(&q->stream, "\nfrom %s\nM 040000 %s \"\"\n\n",
		sb_str(&q->c.parent), sb_str(&q->c.tree));
	sb_reset(&q->cur);
	sb_addf(&q->cur, ":%d", q->marks);
	q->c.open = false;
}

/*
 * Open commit c (its metadata) on parent with tree. Returns 1 for one
 * commit-tree cannot write again.
 */
static int open_from(struct seq *q, const struct cmeta *c, const char *parent,
		     const char *ptree, const char *tree)
{
	if (!c->plain)
		return 1;
	sb_reset(&q->c.author);
	sb_addf(&q->c.author, "%s <%s> %s", c->aname, c->amail, c->adate);
	sb_reset(&q->c.msg);
	sb_adds(&q->c.msg, c->msg);
	sb_reset(&q->c.parent);
	sb_adds(&q->c.parent, parent);
	sb_reset(&q->c.ptree);
	sb_adds(&q->c.ptree, ptree);
	sb_reset(&q->c.tree);
	sb_adds(&q->c.tree, tree);
	q->c.open = true;
	return 0;
}

/* The tree of commit id, into out. */
static int seq_tree_of(struct repo *r, const char *id, struct strbuf *out)
{
	struct cmeta c;

	if (cmeta_read(r, id, &c))
		return -1;
	sb_reset(out);
	sb_adds(out, c.tree);
	cmeta_release(&c);
	return 0;
}

static int pick(struct repo *r, struct seq *q, struct merger *m, const char *id)
{
	struct strbuf ptree = STRBUF_INIT, tree = STRBUF_INIT;
	struct cmeta c;
	int rc;

	if (cmeta_read(r, id, &c))
		return -1;
	rc = !c.plain || !c.parent ? 1 : seq_tree_of(r, c.parent, &ptree);
	/* its parent is the commit so far: it stays as it is */
	if (!rc && !q->c.open && !strcmp(sb_str(&q->cur), c.parent)) {
		sb_reset(&q->cur);
		sb_adds(&q->cur, id);
		sb_reset(&q->tree);
		sb_adds(&q->tree, c.tree);
		goto out;
	}
	if (!rc)
		seq_flush(q);
	if (!rc && !strcmp(sb_str(&ptree), sb_str(&q->tree)))
		sb_adds(&tree, c.tree);
	else if (!rc)
		rc = merge_trees(r, m, sb_str(&ptree), sb_str(&q->tree), c.tree,
				 &tree);
	/* empty, or made empty: what the rebase does with it is its own */
	if (!rc && (!strcmp(c.tree, sb_str(&ptree)) ||
		    !strcmp(sb_str(&tree), sb_str(&q->tree))))
		rc = 1;
	if (!rc)
		rc = open_from(q, &c, sb_str(&q->cur), sb_str(&q->tree),
			       sb_str(&tree));
	if (!rc) {
		sb_reset(&q->tree);
		sb_adds(&q->tree, sb_str(&tree));
	}
out:
	cmeta_release(&c);
	sb_release(&ptree);
	sb_release(&tree);
	return rc;
}

static int fold(struct repo *r, struct seq *q, struct merger *m,
		const struct tseq_step *s)
{
	struct strbuf tree = STRBUF_INIT, ptree = STRBUF_INIT,
		      base = STRBUF_INIT, to = STRBUF_INIT;
	int rc = 0;

	/* the commit so far is one of the series, as it was: amend it */
	if (!q->c.open) {
		struct cmeta c;

		if (sb_str(&q->cur)[0] == ':' ||
		    cmeta_read(r, sb_str(&q->cur), &c))
			return -1;
		rc = !c.parent ? 1 : seq_tree_of(r, c.parent, &ptree);
		if (!rc)
			rc = open_from(q, &c, c.parent, sb_str(&ptree), c.tree);
		cmeta_release(&c);
	}
	if (!rc && s->change) {
		struct cmeta c;

		rc = cmeta_read(r, s->change, &c);
		if (!rc) {
			rc = !c.parent ? 1 : seq_tree_of(r, c.parent, &base);
			if (!rc)
				sb_adds(&to, c.tree);
			cmeta_release(&c);
		}
	} else if (!rc && s->base && s->to) {
		sb_adds(&base, s->base);
		sb_adds(&to, s->to);
	}
	if (!rc && base.len) {
		if (!strcmp(sb_str(&base), sb_str(&q->c.tree)))
			sb_adds(&tree, sb_str(&to));
		else
			rc = merge_trees(r, m, sb_str(&base),
					 sb_str(&q->c.tree), sb_str(&to),
					 &tree);
		/* nothing left of the commit */
		if (!rc && !strcmp(sb_str(&tree), sb_str(&q->c.ptree)))
			rc = 1;
		if (!rc) {
			sb_reset(&q->c.tree);
			sb_adds(&q->c.tree, sb_str(&tree));
			sb_reset(&q->tree);
			sb_adds(&q->tree, sb_str(&tree));
		}
	}
	if (!rc && s->msg) {
		sb_reset(&q->c.msg);
		message_cleanup(s->msg, 0, &q->c.msg);
	}
	sb_release(&tree);
	sb_release(&ptree);
	sb_release(&base);
	sb_release(&to);
	return rc;
}

int tseq_run(struct repo *r, const char *onto, const struct tseq_step *s,
	     size_t n, struct strbuf *new_tip)
{
	struct merger m = { .pid = 0, .buf = STRBUF_INIT };
	struct strbuf out = STRBUF_INIT, all = STRBUF_INIT;
	struct seq q = { 0 };
	char *who = NULL;
	size_t i, prev;
	int rc;

	sb_adds(&q.cur, onto);
	rc = seq_tree_of(r, onto, &q.tree);
	for (i = 0; !rc && i < n; i++)
		rc = s[i].pick ? pick(r, &q, &m, s[i].pick) :
				 fold(r, &q, &m, &s[i]);
	merger_stop(&m);
	if (rc)
		goto out;
	seq_flush(&q);
	sb_reset(new_tip);
	if (!q.marks) {
		sb_adds(new_tip, sb_str(&q.cur));
		goto out;
	}
	/* you as committer, asked only now that no rebase takes over */
	who = git_line(r, "var", "GIT_COMMITTER_IDENT", NULL);
	if (!who) {
		rc = repo_err(r, "cannot tell who you are");
		goto out;
	}
	for (i = 0, prev = 0; i < q.nwho; prev = q.who[i++]) {
		sb_add(&all, q.stream.buf + prev, q.who[i] - prev);
		sb_adds(&all, who);
	}
	sb_add(&all, q.stream.buf + prev, q.stream.len - prev);
	/* every commit in one git, which says the id of the last */
	sb_addf(&all, "get-mark :%d\n", q.marks);
	if (git_in(r, sb_str(&all), all.len, &out, "fast-import", "--quiet",
		   "--force", "--date-format=raw", NULL)) {
		rc = -1;
		goto out;
	}
	sb_rtrim(&out);
	sb_adds(new_tip, sb_str(&out));
out:
	sb_release(&m.buf);
	sb_release(&q.cur);
	sb_release(&q.tree);
	sb_release(&q.c.author);
	sb_release(&q.c.msg);
	sb_release(&q.c.parent);
	sb_release(&q.c.tree);
	sb_release(&q.c.ptree);
	sb_release(&q.stream);
	sb_release(&out);
	sb_release(&all);
	free(q.who);
	free(who);
	return rc;
}

int tseq_empties(struct repo *r, const char *onto, const char *const *picks,
		 size_t n, bool *gone)
{
	struct strbuf tree = STRBUF_INIT, ptree = STRBUF_INIT,
		      next = STRBUF_INIT;
	struct merger m = { .pid = 0, .buf = STRBUF_INIT };
	int rc, count = 0;
	size_t i;

	rc = seq_tree_of(r, onto, &tree);
	for (i = 0; !rc && i < n; i++) {
		struct cmeta c;

		gone[i] = false;
		if (cmeta_read(r, picks[i], &c)) {
			rc = -1;
			break;
		}
		rc = !c.parent ? 1 : seq_tree_of(r, c.parent, &ptree);
		if (!rc && !strcmp(c.tree, sb_str(&ptree))) {
			/* empty from the start: it stays */
		} else if (!rc && !strcmp(sb_str(&ptree), sb_str(&tree))) {
			sb_reset(&tree);
			sb_adds(&tree, c.tree);
		} else if (!rc) {
			rc = merge_trees(r, &m, sb_str(&ptree), sb_str(&tree),
					 c.tree, &next);
			if (!rc && !strcmp(sb_str(&next), sb_str(&tree))) {
				gone[i] = true;
				count++;
			} else if (!rc) {
				sb_reset(&tree);
				sb_adds(&tree, sb_str(&next));
			}
		}
		cmeta_release(&c);
	}
	merger_stop(&m);
	sb_release(&m.buf);
	sb_release(&tree);
	sb_release(&ptree);
	sb_release(&next);
	return rc ? -1 : count;
}

int tseq_finish(struct repo *r, const char *old, const char *new_tip,
		const char *why)
{
	struct strbuf in = STRBUF_INIT;
	int rc;

	sb_addf(&in, "update HEAD %s %s\ndelete " TSEQ_REF "\n", new_tip, old);
	rc = git_in(r, sb_str(&in), in.len, NULL, "update-ref", "-m", why,
		    "--stdin", NULL);
	sb_release(&in);
	/* a git killed after its work moved HEAD all the same */
	if (rc && ref_is(r, "HEAD", new_tip)) {
		tseq_drop(r);
		rc = 0;
	}
	return rc ? -1 : 0;
}

void tseq_drop(struct repo *r)
{
	git_quiet(r, "update-ref", "-d", TSEQ_REF, NULL);
}
