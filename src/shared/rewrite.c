// SPDX-License-Identifier: MIT
/* What a rewrite of the series without a rebase needs (rewrite.h). */
#include "shared/rewrite.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "base/catfile.h"
#include "base/config.h"
#include "base/gitver.h"
#include "base/testpoint.h"
#include "base/util.h"
#include "shared/opstate.h"
#include "shared/rebase.h"

void cmeta_release(struct cmeta *c)
{
	sb_release(&c->raw);
	free(c->tree);
	free(c->parent);
	free(c->aname);
	free(c->amail);
	free(c->adate);
	memset(c, 0, sizeof(*c));
}

int cmeta_read(struct repo *r, const char *oid, struct cmeta *c)
{
	const char *p, *end;
	int parents = 0;
	char type[16];

	memset(c, 0, sizeof(*c));
	c->plain = true;
	if (repo_cat(r, oid, &c->raw, type) || strcmp(type, "commit"))
		return repo_err(r, "cannot read commit %s", oid);
	p = c->raw.buf;
	end = c->raw.buf + c->raw.len;
	while (p < end && *p != '\n') {
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		size_t len = nl ? (size_t)(nl - p) : (size_t)(end - p);

		if (mem_starts_with(p, len, "tree ")) {
			c->tree = xstrndup(p + 5, len - 5);
		} else if (mem_starts_with(p, len, "parent ")) {
			if (!parents++)
				c->parent = xstrndup(p + 7, len - 7);
		} else if (mem_starts_with(p, len, "author ")) {
			const char *lt = memchr(p, '<', len);
			const char *gt = lt ? memchr(lt, '>', len -
						      (size_t)(lt - p)) :
					      NULL;

			if (!lt || !gt || lt == p + 7 || gt + 2 > p + len) {
				c->plain = false;
			} else {
				c->aname = xstrndup(p + 7,
						    (size_t)(lt - 1 - (p + 7)));
				c->amail = xstrndup(lt + 1,
						    (size_t)(gt - lt - 1));
				c->adate = xstrndup(gt + 2,
						    len - (size_t)(gt + 2 - p));
			}
		} else if (mem_starts_with(p, len, "encoding ")) {
			c->plain = false;
		}
		p = nl ? nl + 1 : end;
		/* a signature and such run on over lines starting with a space */
		while (p < end && *p == ' ') {
			nl = memchr(p, '\n', (size_t)(end - p));
			p = nl ? nl + 1 : end;
		}
	}
	c->msg = p < end ? p + 1 : end;
	if (parents > 1 || !c->tree || !c->aname)
		c->plain = false;
	return 0;
}

/* Whether git commit would run a hook of yours on the message. */
static bool commit_hooks(struct repo *r)
{
	static const char *const hooks[] = {
		"hooks/pre-commit", "hooks/prepare-commit-msg",
		"hooks/commit-msg", "hooks/post-commit",
	};
	size_t i;

	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++) {
		const char *path = repo_git_path(r, hooks[i]);

		if (path && !access(path, X_OK))
			return true;
	}
	return false;
}

bool commit_as_git(struct repo *r)
{
	const char *cc = repo_config(r, "core.commentChar");

	return !commit_hooks(r) && !repo_config(r, "commit.cleanup") &&
	       !repo_config(r, "i18n.commitEncoding") &&
	       !repo_config(r, "core.commentString") &&
	       !(cc && !strcmp(cc, "auto"));
}

/*
 * Whether something follows rewritten commits: a post-rewrite hook, or
 * notes copied to them (notes.rewriteRef). git rebase serves both and git
 * replay neither, so the rebase does the move then.
 */
static bool rewrites_followed(struct repo *r)
{
	const char *hook = repo_git_path(r, "hooks/post-rewrite");

	return (hook && !access(hook, X_OK)) ||
	       repo_config(r, "notes.rewriteRef") ||
	       getenv("GIT_NOTES_REWRITE_REF");
}

char *fast_branch(struct repo *r)
{
	bool known;

	if (test_flag("no-fast-move") || !git_at_least(r, 2, 44) ||
	    repo_config_bool(r, "commit.gpgsign", false) ||
	    rewrites_followed(r) || rebase_in_progress(r) ||
	    op_in_progress(r))
		return NULL;
	return repo_head_branch(r, &known);
}
