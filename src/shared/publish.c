// SPDX-License-Identifier: MIT
/* Published history, which no rewrite of git carve touches. */
#include "shared/publish.h"
#include "base/catfile.h"
#include "base/config.h"
#include "base/revs.h"

#include <fnmatch.h>
#include <stdlib.h>
#include <string.h>

/* The carve.rewritableRemote patterns, without refs/remotes/. */
static void patterns(struct repo *r, struct argv *pats)
{
	struct strbuf all = STRBUF_INIT, one = STRBUF_INIT;
	const char *p, *l;
	size_t len;

	repo_config_all(r, "carve.rewritableRemote", true, &all);
	p = sb_str(&all);
	while ((l = next_line(&p, sb_str(&all) + all.len, &len))) {
		if (len > 13 && !strncmp(l, "refs/remotes/", 13)) {
			l += 13;
			len -= 13;
		}
		if (!len)
			continue;
		sb_reset(&one);
		sb_add(&one, l, len);
		argv_push(pats, one.buf);
	}
	sb_release(&all);
	sb_release(&one);
}

void publish_args(struct repo *r, struct argv *a)
{
	struct strbuf ex = STRBUF_INIT;
	struct argv pats = ARGV_INIT;
	size_t i;

	/* every remote's default branch even when a pattern takes it in */
	argv_pushl(a, "--tags", "--glob=refs/remotes/*/HEAD", NULL);
	patterns(r, &pats);
	for (i = 0; i < pats.n; i++) {
		sb_reset(&ex);
		sb_addf(&ex, "--exclude=%s", pats.v[i]);
		argv_push(a, ex.buf);
	}
	argv_push(a, "--remotes");
	argv_clear(&pats);
	sb_release(&ex);
}

/* Whether the remote branch name (without refs/remotes/) is rewritable. */
static bool rewritable(const struct argv *pats, const char *name,
		       const struct argv *defs)
{
	size_t i;

	for (i = 0; i < defs->n; i++)
		if (!strcmp(defs->v[i] + 13, name))
			return false;
	for (i = 0; i < pats->n; i++)
		if (!fnmatch(pats->v[i], name, 0))
			return true;
	return false;
}

/*
 * A tag or a protected remote branch that has commit into name, a tag
 * first. Only for the refusal: git asks every ref.
 */
static void protected_by(struct repo *r, const char *commit,
			 struct strbuf *name)
{
	struct argv defs = ARGV_INIT, pats = ARGV_INIT;
	struct strbuf out = STRBUF_INIT;
	const char *p, *l;
	size_t len;

	if (git_out(r, &out, "for-each-ref", "--contains", commit,
		    "--format=%(refname)", "refs/tags/", "refs/remotes/", NULL))
		sb_reset(&r->err);
	patterns(r, &pats);
	repo_remote_heads(r, &defs);
	p = sb_str(&out);
	while ((l = next_line(&p, sb_str(&out) + out.len, &len))) {
		bool tag = len > 10 && !strncmp(l, "refs/tags/", 10);
		struct strbuf one = STRBUF_INIT;

		sb_add(&one, l, len);
		if (tag) {
			sb_reset(name);
			sb_addf(name, "tag %s", one.buf + 10);
		} else if (!name->len && len > 13 &&
			   strcmp(one.buf + len - 5, "/HEAD") &&
			   !rewritable(&pats, one.buf + 13, &defs)) {
			sb_adds(name, one.buf + 13);
		}
		sb_release(&one);
		if (tag)
			break;
	}
	argv_clear(&pats);
	sb_release(&out);
	argv_clear(&defs);
}

/* The refusal for published commit, with the tag or branch that has it. */
static int refuse_named(struct repo *r, const char *commit)
{
	struct strbuf name = STRBUF_INIT;
	int rc;

	protected_by(r, commit, &name);
	rc = repo_err(r,
		      "%.7s is published%s%s%s: git carve does not "
		      "rewrite it",
		      commit, name.len ? " (" : "", sb_str(&name),
		      name.len ? ")" : "");
	sb_release(&name);
	return rc;
}

/* The commits of tip that base has not, and published ones left out. */
static int range_list(struct repo *r, const char *base, const char *tip,
		      bool published, struct strbuf *out)
{
	struct strbuf not = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	int rc;

	argv_pushl(&a, "rev-list", tip, NULL);
	if (base) {
		sb_addf(&not, "^%s", base);
		argv_push(&a, not.buf);
	}
	if (published) {
		argv_push(&a, "--not");
		publish_args(r, &a);
	}
	argv_push(&a, "--");
	rc = git_argv(r, &a, out, NULL);
	argv_clear(&a);
	sb_release(&not);
	return rc;
}

int publish_refuse(struct repo *r, const char *base, const char *tip)
{
	struct strbuf all = STRBUF_INIT, mine = STRBUF_INIT;
	struct strbuf one = STRBUF_INIT;
	const char *p, *l;
	size_t len;
	int rc = 0;

	if (range_list(r, base, tip, false, &all) ||
	    range_list(r, base, tip, true, &mine)) {
		rc = repo_err(r, "cannot tell what is published: nothing "
				 "rewritten");
		goto out;
	}
	if (all.len == mine.len)
		goto out;
	/* newest first: the first one left out is published */
	p = sb_str(&all);
	while ((l = next_line(&p, sb_str(&all) + all.len, &len))) {
		sb_reset(&one);
		sb_add(&one, l, len);
		if (!strstr(sb_str(&mine), one.buf))
			break;
	}
	rc = refuse_named(r, one.buf);
out:
	sb_release(&all);
	sb_release(&mine);
	sb_release(&one);
	return rc;
}

int publish_refuse_from(struct repo *r, const char *commit)
{
	char *full = repo_rev(r, commit);
	struct strbuf out = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	int rc = 0;

	/* commit itself, unless a published ref has it: one git */
	argv_pushl(&a, "rev-list", "-n", "1", full ? full : commit, "--not",
		   NULL);
	publish_args(r, &a);
	argv_push(&a, "--");
	if (!full || git_argv(r, &a, &out, NULL)) {
		rc = repo_err(r,
			      "cannot tell whether %s is published: "
			      "nothing rewritten",
			      commit);
	} else if (strncmp(sb_str(&out), full, strlen(full))) {
		rc = refuse_named(r, full);
	}
	argv_clear(&a);
	sb_release(&out);
	free(full);
	return rc;
}

char *publish_name_at(struct repo *r, const char *commit)
{
	struct strbuf out = STRBUF_INIT, name = STRBUF_INIT;
	struct argv defs = ARGV_INIT, pats = ARGV_INIT;
	struct strbuf one = STRBUF_INIT;
	const char *p, *end;

	if (git_out(r, &out, "log", "-1", "--no-show-signature", "--format=%D",
		    "--decorate-refs=refs/tags/",
		    "--decorate-refs=refs/remotes/", commit, "--", NULL))
		sb_reset(&r->err);
	sb_rtrim(&out);
	patterns(r, &pats);
	repo_remote_heads(r, &defs);
	/* "tag: v1, origin/x, origin/HEAD": a tag, else a protected branch */
	for (p = sb_str(&out); *p; p = *end ? end + 2 : end) {
		end = strstr(p, ", ");
		if (!end)
			end = p + strlen(p);
		sb_reset(&one);
		sb_add(&one, p, (size_t)(end - p));
		if (starts_with(one.buf, "tag: ")) {
			sb_reset(&name);
			sb_adds(&name, one.buf + 5);
			break;
		}
		if (!name.len &&
		    (one.len < 5 || strcmp(one.buf + one.len - 5, "/HEAD")) &&
		    !rewritable(&pats, one.buf, &defs))
			sb_adds(&name, one.buf);
	}
	argv_clear(&pats);
	sb_release(&out);
	sb_release(&one);
	argv_clear(&defs);
	if (!name.len)
		sb_adds(&name, "published");
	return sb_detach(&name);
}

char *publish_rewritable_at(struct repo *r, const char *commit)
{
	struct strbuf out = STRBUF_INIT, one = STRBUF_INIT;
	struct argv defs = ARGV_INIT, pats = ARGV_INIT;
	const char *p, *l;
	char *name = NULL;
	size_t len;

	patterns(r, &pats);
	if (!pats.n || git_out(r, &out, "rev-list", "-n1", commit, "--not",
			       "--remotes", NULL))
		goto out;
	/* on no remote branch */
	if (out.len)
		goto out;
	repo_remote_heads(r, &defs);
	if (git_out(r, &out, "for-each-ref", "--contains", commit,
		    "--format=%(refname)", "refs/remotes/", NULL))
		goto out;
	p = sb_str(&out);
	while (!name && (l = next_line(&p, sb_str(&out) + out.len, &len))) {
		sb_reset(&one);
		sb_add(&one, l, len);
		if (len > 13 && strcmp(one.buf + len - 5, "/HEAD") &&
		    rewritable(&pats, one.buf + 13, &defs))
			name = xstrdup(one.buf + 13);
	}
out:
	sb_reset(&r->err);
	argv_clear(&pats);
	sb_release(&out);
	sb_release(&one);
	argv_clear(&defs);
	return name;
}
