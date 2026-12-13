// SPDX-License-Identifier: MIT
#include "ops/ask.h"
#include "base/catfile.h"
#include "base/revs.h"
#include "ops/split.h"
#include "read/status.h"
#include "shared/treecheck.h"

#include <stdlib.h>
#include <string.h>

char *ask_commit(struct repo *r, const char *rev, int abbrev, bool quote)
{
	struct strbuf spec = STRBUF_INIT, l = STRBUF_INIT;
	char *oid, *sub = NULL;

	if (!abbrev)
		return repo_commit_oneline(r, rev, quote);
	sb_addf(&spec, "%s^{commit}", rev);
	oid = repo_rev(r, spec.buf);
	if (oid)
		sub = repo_commit_subject(r, oid);
	if (sub)
		sb_addf(&l, quote ? "%.*s \"%s\"" : "%.*s %s", abbrev, oid,
			sub);
	free(oid);
	free(sub);
	sb_release(&spec);
	if (!l.len) {
		sb_release(&l);
		return NULL;
	}
	return sb_detach(&l);
}

void ask_split(struct repo *r, const char *older, int abbrev, struct strbuf *q)
{
	char *line = ask_commit(r, older ? older : "HEAD", abbrev, true);

	if (older)
		sb_addf(q,
			"Split %s (the commits above it are replayed when it "
			"is finished)?",
			line ? line : older);
	else
		sb_addf(q, "Split HEAD %s?", line ? line : "(none)");
	free(line);
}

void ask_split_abort(struct repo *r, struct strbuf *q)
{
	struct split_state st;

	split_state_load(r, &st);
	sb_addf(q, "Abort the split and restore %.7s?", st.orig ? st.orig : "");
	split_state_release(&st);
}

void ask_split_abort_force(const char *why, struct strbuf *q)
{
	sb_addf(q, "%s \xe2\x80\x94 %s?", why,
		strstr(why, "forgets") ? "forget it" : "discard them");
}

void ask_split_fixup(struct repo *r, int abbrev, struct strbuf *q)
{
	char *line = ask_commit(r, "HEAD", abbrev, false);

	sb_addf(q, "Move it into %.200s, the commit below the split?",
		line ? line : "HEAD");
	free(line);
}

bool ask_bulk(size_t n, bool unstage, bool filtered, struct strbuf *q)
{
	if (n <= BULK_ASK)
		return false;
	sb_addf(q, "%s %zu files%s?", unstage ? "Unstage" : "Stage", n,
		filtered ? " that match the filter" : "");
	return true;
}

void ask_discard_lines(size_t n, struct strbuf *q)
{
	sb_addf(q,
		"Discard %zu changed line%s from the work tree? ({undo} undoes "
		"it)",
		n, n == 1 ? "" : "s");
}

void ask_discard_file(const char *path, const char *from, bool untracked,
		      struct strbuf *q)
{
	if (from)
		sb_addf(q,
			"Discard the rename %.200s -> %.200s? (the new file is "
			"deleted, the old one back; {undo} undoes it)",
			from, path);
	else
		sb_addf(q,
			"Discard all unstaged changes of %.200s%s? ({undo} "
			"undoes it)",
			path,
			untracked ? " (an untracked file: it is deleted)" : "");
}

void ask_remove(const char *path, struct strbuf *q)
{
	sb_addf(q, "Delete %.200s and stage its deletion? ({undo} undoes it)",
		path);
}

void ask_ignore(const char *path, struct strbuf *q)
{
	struct strbuf pat = STRBUF_INIT;

	exclude_pattern(path, &pat);
	sb_addf(q, "Add %.200s to .git/info/exclude?", pat.buf);
	sb_release(&pat);
}

void ask_take_side(bool theirs, const char *path, struct strbuf *q)
{
	sb_addf(q,
		"Take %s for all of %.200s? Resolutions already made in it "
		"are lost",
		theirs ? "theirs" : "ours", path);
}

void ask_drop(bool one, struct strbuf *q)
{
	sb_adds(q, one ? "Drop the line from the commit (and the work tree)? "
			 "({undo} undoes it)" :
			 "Drop the selected lines (or the file) from the "
			 "commit and the work tree? ({undo} undoes it)");
}

bool ask_keep(struct repo *r, struct strbuf *q)
{
	char *k = keep_question(r);

	if (!k)
		return false;
	sb_adds(q, k);
	free(k);
	return true;
}

void ask_undo_force(const char *why, struct strbuf *q)
{
	/* without the hint of the CLI */
	const char *hint = strstr(why, " (use --force");

	sb_addf(q, "%.*s. Undo anyway?",
		(int)(hint && hint - why < 150 ? hint - why : 150), why);
}

void ask_squash(struct repo *r, const struct squash_plan *p, struct strbuf *q)
{
	char *subj = repo_commit_subject(r, p->c[p->first].id);

	sb_addf(q,
		"Squash %d fixup%s into %d commit%s, from %.7s \"%.80s\" up%s?",
		p->nfix, p->nfix == 1 ? "" : "s", p->ntargets,
		p->ntargets == 1 ? "" : "s", p->c[p->first].id,
		subj ? subj : "",
		p->left.len ?
			" (some have no commit in the series: they stay)" :
			"");
	free(subj);
}

void ask_tidy(const struct strbuf *preview, struct strbuf *q)
{
	const char *p = sb_str(preview);
	int n = 0;

	for (; *p; p += strcspn(p, "\n") + (p[strcspn(p, "\n")] != 0))
		n += *p != ' ';
	sb_addf(q, "Tidy the trailers of %d commit%s as below?\n%s", n,
		n == 1 ? "" : "s", sb_str(preview));
	sb_rtrim(q);
}

size_t sel_lines(const char *spec)
{
	const char *p = spec;
	size_t n = 0;

	if (!p)
		return 0;
	while (*p) {
		long a, b;

		p += strspn(p, " ,");
		if (!strncmp(p, "new:", 4) || !strncmp(p, "old:", 4))
			p += 4;
		else if (*p == 'n' || *p == 'o')
			p++;
		if (parse_long(p, &p, &a))
			break;
		b = a;
		if (*p == '-' && parse_long(p + 1, &p, &b))
			break;
		n += b >= a ? (size_t)(b - a) + 1 : 1;
	}
	return n;
}
