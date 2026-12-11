// SPDX-License-Identifier: MIT
/*
 * absorb's plan against the diff as it is when it is done: its blocks
 * found again by their work-tree lines and their content.
 */
#include "ops/absorbmatch.h"
#include "read/diff.h"

#include <stdlib.h>
#include <string.h>

/*
 * The lines of a -U0 hunk, to know it again: another at the same place
 * after the file changed is not it. Not its old side's place, which a
 * fixup of an earlier block of the file moves.
 */
char *absorb_hunk_body(const struct hunk *hk)
{
	struct strbuf b = STRBUF_INIT;
	size_t i;

	for (i = 0; i < hk->nlines; i++) {
		sb_addch(&b, hk->lines[i].op);
		sb_add(&b, hk->lines[i].text, hk->lines[i].len);
		sb_adds(&b, hk->lines[i].no_eol ? "\n\\\n" : "\n");
	}
	return sb_detach(&b);
}

/* The selection of a -U0 hunk, such as "o5-7,n5-8". */
char *absorb_hunk_spec(const struct hunk *hk)
{
	struct strbuf spec = STRBUF_INIT;

	if (hk->old_count)
		sb_addf(&spec, "o%d-%d", hk->old_start,
			hk->old_start + hk->old_count - 1);
	if (hk->new_count)
		sb_addf(&spec, "%sn%d-%d", spec.len ? "," : "", hk->new_start,
			hk->new_start + hk->new_count - 1);
	return sb_detach(&spec);
}

/* The hunk of fd that is plan hunk a, or NULL when the file changed. */
static const struct hunk *same_hunk(const struct absorb_hunk *a,
				    const struct fdiff *fd)
{
	const struct hunk *found = NULL;
	size_t h;

	for (h = 0; !found && h < fd->nhunks; h++) {
		const struct hunk *hk = &fd->hunks[h];
		char *b;

		if (hk->new_start != a->new_start ||
		    hk->new_count != a->new_count)
			continue;
		b = absorb_hunk_body(hk);
		if (a->body && !strcmp(b, a->body))
			found = hk;
		free(b);
	}
	return found;
}

/*
 * Planned hunks are found again by their work-tree lines and content,
 * which moving other hunks into commits does not change.
 */
void absorb_target_spec(const struct absorb_hunk *v, size_t n,
			const char *target, const struct fdiff *fd,
			struct strbuf *spec, int *count)
{
	const char *path = fd->new_path ? fd->new_path : fd->old_path;
	const struct hunk *hk;
	size_t i;
	char *s;

	for (i = 0; path && i < n; i++) {
		if (!v[i].target || strcmp(v[i].target, target) ||
		    strcmp(v[i].path, path))
			continue;
		hk = same_hunk(&v[i], fd);
		if (!hk)
			continue;
		s = absorb_hunk_spec(hk);
		sb_addf(spec, "%s%s", spec->len ? "," : "", s);
		free(s);
		(*count)++;
	}
}

/* Every block of the plan with a target is in fds as it was planned. */
int absorb_plan_holds(struct repo *r, const struct absorb_hunk *v, size_t n,
		      char **targets, size_t nt, const struct fdiff *fds,
		      size_t nf)
{
	struct strbuf spec = STRBUF_INIT;
	int found = 0;
	size_t f, t;

	for (f = 0; f < nf; f++)
		for (t = 0; t < nt; t++)
			absorb_target_spec(v, n, targets[t], &fds[f], &spec,
					   &found);
	sb_release(&spec);
	for (t = 0; t < n; t++)
		found -= v[t].target != NULL;
	return found ? repo_err(r, "files changed since the plan: absorb "
				   "again") :
		       0;
}
