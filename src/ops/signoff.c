// SPDX-License-Identifier: MIT
/*
 * Signed-off-by on the commits of the series that have none. The messages
 * change and nothing else, so the commits are made again on their own
 * trees with one git fast-import (treeseq.h) and no merge: one git lists
 * the series, the cat-file in use reads it, one writes it and one moves
 * the branch, whatever the number of commits.
 */
#include "ops/signoff.h"
#include "base/catfile.h"
#include "base/spawn.h"
#include "base/config.h"
#include "shared/message.h"
#include "shared/opstate.h"
#include "shared/rebase.h"
#include "shared/rewrite.h"
#include "shared/trailers.h"
#include "shared/treeseq.h"

#include <stdlib.h>
#include <string.h>

/*
 * The commits of base..HEAD, or else of the series as the Series pane has
 * it (series_revs), oldest first.
 */
static int series_ids(struct repo *r, const char *base, struct argv *ids)
{
	struct strbuf out = STRBUF_INIT, range = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	const char *pos, *end, *l;
	size_t len;
	int rc = 0;

	argv_pushl(&a, "rev-list", "--first-parent", "--parents", "--reverse",
		   NULL);
	if (base) {
		sb_addf(&range, "%s..HEAD", base);
		argv_push(&a, range.buf);
	} else if (series_revs(r, &a, NULL)) {
		/* not the whole history, which may be others' */
		rc = repo_err(r, "no upstream and no remote-tracking branch: "
				 "give the commit the series starts after");
	}
	argv_push(&a, "--");
	if (!rc && run_git(&a, NULL, &out, NULL))
		rc = repo_err(r, SERIES_LIST_ERR);
	pos = sb_str(&out);
	end = pos + out.len;
	while (!rc && (l = next_line(&pos, end, &len))) {
		char *line = xstrndup(l, len), *sp = strchr(line, ' ');

		/* a merge has two parents */
		if (sp && strchr(sp + 1, ' '))
			rc = repo_err(r,
				      "%.7s is a merge: sign off with git "
				      "rebase",
				      line);
		if (sp)
			*sp = '\0';
		argv_push(ids, line);
		free(line);
	}
	argv_clear(&a);
	sb_release(&out);
	sb_release(&range);
	return rc;
}

/*
 * The steps of the rewrite from the first commit without the line on, and
 * the new messages they point to, into s and msgs. Returns how many
 * commits get it, -1 on errors.
 */
static long plan(struct repo *r, const struct argv *ids, const char *line,
		 struct tseq_step *s, size_t *ns, struct argv *msgs,
		 long *first)
{
	struct strbuf m = STRBUF_INIT;
	long got = 0;
	size_t i;

	*ns = 0;
	*first = -1;
	for (i = 0; i < ids->n; i++) {
		struct cmeta c;

		if (cmeta_read(r, ids->v[i], &c)) {
			sb_release(&m);
			return -1;
		}
		if (trailers_add(c.msg, strlen(c.msg), line, &m)) {
			if (*first < 0)
				*first = (long)i;
			argv_push(msgs, sb_str(&m));
			got++;
		} else {
			argv_push(msgs, "");
		}
		cmeta_release(&c);
	}
	for (i = *first < 0 ? ids->n : (size_t)*first; i < ids->n; i++) {
		s[(*ns)++].pick = ids->v[i];
		if (*msgs->v[i])
			s[(*ns)++].msg = msgs->v[i];
	}
	sb_release(&m);
	return got;
}

static int refuse(struct repo *r)
{
	bool known;
	char *b;

	if (rebase_in_progress(r))
		return repo_err(r, REBASE_BUSY_MSG);
	if (op_in_progress(r))
		return repo_err(r, OP_BUSY_MSG);
	if (repo_config_bool(r, "commit.gpgsign", false))
		return repo_err(r, "commits are signed with gpg: sign off "
				   "with git rebase");
	b = repo_head_branch(r, &known);
	if (!b)
		return repo_err(r, "HEAD is not on a branch");
	free(b);
	return 0;
}

int series_signoff(struct repo *r, const char *base, struct strbuf *msg)
{
	char *line = NULL, *head = NULL, *onto = NULL, *was = NULL, *now = NULL;
	struct argv ids = ARGV_INIT, msgs = ARGV_INIT;
	struct strbuf tip = STRBUF_INIT;
	struct tseq_step *s = NULL;
	long got = 0, first;
	int rc = -1;
	size_t ns;

	if (refuse(r))
		goto out;
	line = signoff_line(r);
	if (!line || !(head = repo_rev(r, "HEAD")) || series_ids(r, base, &ids))
		goto out;
	s = xcalloc(2 * ids.n + 1, sizeof(*s));
	got = plan(r, &ids, line, s, &ns, &msgs, &first);
	if (got <= 0 || first < 0 || !ids.v) {
		rc = got < 0 ? -1 : 0;
		if (!rc)
			sb_adds(msg,
				"every commit of the series is signed off");
		goto out;
	}
	sb_addf(&tip, "%s^", ids.v[first]);
	onto = first ? xstrdup(ids.v[first - 1]) : repo_rev(r, tip.buf);
	if (!onto) {
		repo_err(r, "cannot sign off the root commit");
		goto out;
	}
	rc = tseq_run(r, onto, s, ns, &tip);
	if (rc > 0)
		repo_err(r, "a commit cannot be written again as it is (an "
			    "encoding): sign off with git rebase");
	if (rc)
		goto out;
	/* only the messages changed */
	was = repo_tree(r, head);
	now = repo_tree(r, tip.buf);
	if (!was || !now || strcmp(was, now)) {
		tseq_drop(r);
		rc = repo_err(r, "the series would change: nothing signed off");
		goto out;
	}
	rc = tseq_finish(r, head, tip.buf, "carve: sign off");
	if (!rc)
		sb_addf(msg, "signed off %ld commit%s", got,
			got == 1 ? "" : "s");
out:
	free(line);
	free(head);
	free(onto);
	free(was);
	free(now);
	free(s);
	argv_clear(&ids);
	argv_clear(&msgs);
	sb_release(&tip);
	return rc;
}
