// SPDX-License-Identifier: MIT
/*
 * squash, as git rebase --autosquash does it, amend! too on any git, with
 * the tree of the series kept.
 */
#include "ops/squash.h"
#include "ops/series.h"
#include "shared/opstate.h"
#include "shared/rebase.h"
#include "base/spawn.h"
#include "base/catfile.h"
#include "ops/fixup.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * "fixup! ", "amend! ", "squash! " (repeated too) off a subject; *kind
 * the first one ('f', 'a', 's'), 0 for none, as git's autosquash reads
 * them.
 */
static const char *strip_fixup(const char *s, char *kind)
{
	*kind = 0;
	for (;;) {
		char k = starts_with(s, "fixup! ")  ? 'f' :
			 starts_with(s, "amend! ")  ? 'a' :
			 starts_with(s, "squash! ") ? 's' :
						      0;

		if (!k)
			return s;
		if (!*kind)
			*kind = k;
		s += k == 's' ? 8 : 7;
	}
}

static bool is_hex_prefix(const char *s, const char *id)
{
	size_t n = strlen(s);

	if (n < 4 || n > 40 || strspn(s, "0123456789abcdef") != n)
		return false;
	return !strncmp(s, id, n);
}

/*
 * The target of fixup i, an index below i or -1 for none, as git finds it.
 * That is the oldest commit with that subject, else the commit the subject
 * is an id prefix of, else the oldest whose subject starts with it.
 */
static long sq_target(const struct squash_plan *p, size_t i)
{
	const char *t;
	char kind;
	size_t j;

	t = strip_fixup(p->c[i].subject, &kind);

	for (j = 0; j < i; j++)
		if (!p->c[j].kind && !strcmp(p->c[j].subject, t))
			return (long)j;
	for (j = 0; j < i; j++)
		if (!p->c[j].kind && is_hex_prefix(t, p->c[j].id))
			return (long)j;
	for (j = 0; j < i; j++)
		if (!p->c[j].kind && *t && starts_with(p->c[j].subject, t))
			return (long)j;
	return -1;
}

/* Single-quoted for sh. */
static void sq_quote(struct strbuf *sb, const char *s)
{
	sb_addch(sb, '\'');
	for (; *s; s++) {
		if (*s == '\'')
			sb_adds(sb, "'\\''");
		else
			sb_addch(sb, *s);
	}
	sb_addch(sb, '\'');
}

void squash_plan_release(struct squash_plan *p)
{
	size_t i;

	for (i = 0; i < p->n; i++) {
		free(p->c[i].id);
		free(p->c[i].subject);
		free(p->c[i].body);
	}
	free(p->c);
	free(p->tip);
	sb_release(&p->todo);
	sb_release(&p->left);
	memset(p, 0, sizeof(*p));
}

int squash_plan(struct repo *r, const char *base, struct squash_plan *p)
{
	struct strbuf out = STRBUF_INIT, range = STRBUF_INIT;
	size_t i, alloc = 0, nmsg = 0;
	struct argv a = ARGV_INIT;
	const char *pos, *end;
	long first = -1;
	int rc = -1;

	memset(p, 0, sizeof(*p));
	p->tip = repo_rev(r, "HEAD");
	if (!p->tip)
		return repo_err(r, "no commits yet");
	/*
	 * The series, base..HEAD or else series_revs, since the squash
	 * starts at the oldest target anyway. One git gives id, parents,
	 * subject and message of each, newest first.
	 */
	argv_pushl(&a, "log", "--no-color", "--first-parent",
		   "--format=%x1e%H %P%x1f%s%x1f%B", NULL);
	if (base) {
		sb_addf(&range, "%s..HEAD", base);
		argv_push(&a, range.buf);
	} else {
		series_revs(r, &a, NULL);
	}
	argv_push(&a, "--");
	if (run_git(&a, NULL, &out, NULL)) {
		repo_err(r, "cannot list the commits of the series");
		goto out;
	}
	/* the records come newest first and are stored oldest first */
	for (end = sb_str(&out) + out.len; end > sb_str(&out);) {
		const char *rec, *rec_end = end, *us1, *us2, *sp;
		struct squash_commit *c;

		pos = end;
		while (pos > sb_str(&out) && pos[-1] != '\x1e')
			pos--;
		rec = pos;
		end = pos > sb_str(&out) ? pos - 1 : pos;
		us1 = memchr(rec, '\x1f', (size_t)(rec_end - rec));
		us2 = us1 ? memchr(us1 + 1, '\x1f',
				   (size_t)(rec_end - us1 - 1)) :
			    NULL;
		if (!us2)
			continue;
		ALLOC_GROW(p->c, p->n + 1, alloc);
		c = &p->c[p->n++];
		memset(c, 0, sizeof(*c));
		sp = memchr(rec, ' ', (size_t)(us1 - rec));
		c->id = xstrndup(rec,
				 sp ? (size_t)(sp - rec) : (size_t)(us1 - rec));
		for (; sp && sp < us1;
		     sp = memchr(sp + 1, ' ', (size_t)(us1 - sp - 1)))
			c->nparents++;
		c->subject = xstrndup(us1 + 1, (size_t)(us2 - us1 - 1));
		strip_fixup(c->subject, &c->kind);
		if (c->kind == 'a') {
			const char *msg = us2 + 1, *rest;
			/* the new message follows the subject's paragraph */
			struct strbuf b = STRBUF_INIT;
			size_t bl;

			sb_add(&b, msg, (size_t)(rec_end - msg));
			rest = strstr(sb_str(&b), "\n\n");
			c->body = xstrdup(rest ? rest + 2 : "");
			sb_release(&b);
			bl = strlen(c->body);
			while (bl && (c->body[bl - 1] == '\n' ||
				      c->body[bl - 1] == ' '))
				c->body[--bl] = '\0';
			if (!bl)
				c->kind = 'f'; /* no message, a fixup */
		}
	}
	if (!p->n) {
		repo_err(r, "no commits in %s", base ? range.buf : "HEAD");
		goto out;
	}
	for (i = 0; i < p->n; i++) {
		p->c[i].target = p->c[i].kind ? sq_target(p, i) : -1;
		if (p->c[i].kind && p->c[i].target < 0) {
			sb_addf(&p->left, "%.7s %s\n", p->c[i].id,
				p->c[i].subject);
			p->c[i].kind = 0; /* stays where it is */
			continue;
		}
		if (p->c[i].kind) {
			p->nfix++;
			if (first < 0 || p->c[i].target < first)
				first = p->c[i].target;
		}
	}
	if (first < 0) {
		repo_err(r, "no fixup!, amend! or squash! commit to squash%s",
			 p->left.len ? " (none has its commit in the series)" :
				       "");
		goto out;
	}
	for (i = (size_t)first; i < p->n; i++) {
		if (p->c[i].nparents > 1) {
			repo_err(r,
				 "%.7s is a merge commit: squash needs a "
				 "series without merges",
				 p->c[i].id);
			goto out;
		}
	}
	/* the todo has each commit, then its fixups in their order */
	p->first = (size_t)first;
	for (i = (size_t)first; i < p->n; i++) {
		bool any = false;
		size_t j;

		if (p->c[i].kind)
			continue;
		sb_addf(&p->todo, "pick %s\n", p->c[i].id);
		for (j = i + 1; j < p->n; j++) {
			char name[32], *path;

			if (!p->c[j].kind || p->c[j].target != (long)i)
				continue;
			any = true;
			sb_addf(&p->todo, "%s %s\n",
				p->c[j].kind == 's' ? "squash" : "fixup",
				p->c[j].id);
			if (p->c[j].kind != 'a')
				continue;
			/* amend!: its message replaces the commit's */
			snprintf(name, sizeof(name), "squash-msg-%zu", ++nmsg);
			path = carve_path(r, name);
			sb_adds(&p->todo, "exec git commit -q --amend "
					  "--no-verify --allow-empty -F ");
			sq_quote(&p->todo, path);
			sb_addch(&p->todo, '\n');
			free(path);
		}
		p->ntargets += any;
	}
	rc = 0;
out:
	if (rc)
		squash_plan_release(p);
	argv_clear(&a);
	sb_release(&out);
	sb_release(&range);
	return rc;
}

int squash_run(struct repo *r, struct squash_plan *p)
{
	struct strbuf seq = STRBUF_INIT;
	char *todo = NULL, *tree = NULL;
	size_t i, nmsg = 0;
	int rc = -1;

	if (rebase_in_progress(r))
		return repo_err(r, REBASE_BUSY_MSG);
	if (op_in_progress(r))
		return repo_err(r, OP_BUSY_MSG);
	/* the same content in other commits, and the tree must not change */
	sb_addf(&seq, "%s^{tree}", p->tip);
	tree = repo_rev(r, seq.buf);
	sb_reset(&seq);
	if (!tree || state_str_set(r, "op", "squash") ||
	    state_str_set(r, "target", p->c[p->first].id) ||
	    state_str_set(r, "tip", p->tip) ||
	    state_str_set(r, "cached", "1") ||
	    state_str_set(r, "expect-tree", tree) ||
	    state_write(r, "squash-todo", p->todo.buf, p->todo.len))
		goto fail;
	for (i = p->first; i < p->n; i++) {
		char name[32];

		if (p->c[i].kind != 'a')
			continue;
		snprintf(name, sizeof(name), "squash-msg-%zu", ++nmsg);
		if (state_write(r, name, p->c[i].body, strlen(p->c[i].body)))
			goto fail;
	}
	/* the todo is ours and replaces git's list */
	todo = carve_path(r, "squash-todo");
	sb_adds(&seq, "cp ");
	sq_quote(&seq, todo);
	sb_adds(&seq, " \"$1\" #");
	/*
	 * the work tree as it is, put back after the rebase (a clean one
	 * stays as it is)
	 */
	rc = save_worktree(r);
	if (rc < 0 || (!rc && git_quiet(r, "reset", "-q", "--hard", NULL))) {
		rc = -1;
		goto fail;
	}
	rc = rebase_from(r, p->c[p->first].id, seq.buf, false);
	if (rc == 1) {
		rc = rebase_stopped(r, "the squash");
	} else if (rc < 0) {
		series_abort(r);
		rc = -1;
	} else {
		rc = fixup_finish(r);
	}
	goto out;
fail:
	state_remove(r);
out:
	free(todo);
	free(tree);
	sb_release(&seq);
	return rc;
}

void squash_describe(const struct squash_plan *p, struct strbuf *out)
{
	size_t i;

	for (i = p->first; i < p->n; i++)
		if (p->c[i].kind)
			sb_addf(out, "%.7s %s -> %.7s %s\n", p->c[i].id,
				p->c[i].subject, p->c[p->c[i].target].id,
				p->c[p->c[i].target].subject);
	if (p->left.len)
		sb_addf(out, "kept (no commit of theirs in the series):\n%s",
			p->left.buf);
}

void squash_summary(const struct squash_plan *p, struct strbuf *out)
{
	sb_addf(out, "squashed %d fixup%s into %d commit%s", p->nfix,
		p->nfix == 1 ? "" : "s", p->ntargets,
		p->ntargets == 1 ? "" : "s");
}
