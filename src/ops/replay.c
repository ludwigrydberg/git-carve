// SPDX-License-Identifier: MIT
/*
 * Commits made again and replayed without a rebase, for the changes of
 * the series made on trees (replay.h).
 */
#include "ops/replay.h"
#include "base/gitver.h"
#include "base/spawn.h"

#include <string.h>

int commit_again(struct repo *r, const struct cmeta *c, const char *tree,
		 const char *parent, struct strbuf *out)
{
	struct strbuf n = STRBUF_INIT, m = STRBUF_INIT, d = STRBUF_INIT;
	struct strbuf e = STRBUF_INIT;
	struct run_opts o = { 0 };
	struct argv a = ARGV_INIT;
	const char *env[4];
	int rc;

	sb_addf(&n, "GIT_AUTHOR_NAME=%s", c->aname);
	sb_addf(&m, "GIT_AUTHOR_EMAIL=%s", c->amail);
	sb_addf(&d, "GIT_AUTHOR_DATE=%s", c->adate);
	env[0] = n.buf;
	env[1] = m.buf;
	env[2] = d.buf;
	env[3] = NULL;
	o.env = env;
	o.in = c->msg;
	o.inlen = strlen(c->msg);
	argv_pushl(&a, "commit-tree", "--no-gpg-sign", tree, NULL);
	if (parent)
		argv_pushl(&a, "-p", parent, NULL);
	argv_pushl(&a, "-F", "-", NULL);
	sb_reset(out);
	rc = run_git(&a, &o, out, &e);
	sb_rtrim(out);
	if (rc)
		rc = git_fail(r, "commit-tree", &e);
	argv_clear(&a);
	sb_release(&n);
	sb_release(&m);
	sb_release(&d);
	sb_release(&e);
	return rc;
}

int replay_ref(struct repo *r, const char *onto, const char *old,
	       const char *ref, struct strbuf *out)
{
	struct strbuf range = STRBUF_INIT, res = STRBUF_INIT, e = STRBUF_INIT,
		      want = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	const char *p;
	int rc;

	sb_addf(&range, "%s..%s", old, ref);
	argv_pushl(&a, "replay", "--onto", onto, NULL);
	/* git carve moves the branch after its checks */
	if (git_can(r, GIT_REPLAY_REF_ACTION))
		argv_push(&a, "--ref-action=print");
	argv_push(&a, range.buf);
	rc = run_git(&a, NULL, &res, &e);
	if (rc) {
		sb_rtrim(&e);
		repo_err(r, "the later commits do not replay without a "
			    "conflict");
		rc = 1;
		goto out;
	}
	sb_addf(&want, "update %s ", ref);
	p = strstr(sb_str(&res), want.buf);
	if (!p) {
		rc = 1;
		repo_err(r, "git replay did not say where the branch goes");
		goto out;
	}
	p += want.len;
	sb_reset(out);
	sb_add(out, p, strcspn(p, " \n"));
out:
	argv_clear(&a);
	sb_release(&range);
	sb_release(&res);
	sb_release(&e);
	sb_release(&want);
	return rc;
}

int replay(struct repo *r, const char *onto, const char *old,
	   const char *branch, struct strbuf *out)
{
	struct strbuf ref = STRBUF_INIT;
	int rc;

	sb_addf(&ref, "refs/heads/%s", branch);
	rc = replay_ref(r, onto, old, ref.buf, out);
	sb_release(&ref);
	return rc;
}

int nth_parent(struct repo *r, const char *tip, long n, struct strbuf *out)
{
	struct cmeta c;

	sb_reset(out);
	sb_adds(out, tip);
	while (n-- > 0) {
		if (cmeta_read(r, out->buf, &c))
			return -1;
		if (!c.parent) {
			cmeta_release(&c);
			return repo_err(r, "the series is shorter than it was");
		}
		sb_reset(out);
		sb_adds(out, c.parent);
		cmeta_release(&c);
	}
	return 0;
}

int replay_above(struct repo *r, const char *onto, const char *old, long depth,
		 const char *branch, struct strbuf *out)
{
	if (depth > 0)
		return replay(r, onto, old, branch, out);
	sb_reset(out);
	sb_adds(out, onto);
	return 0;
}
