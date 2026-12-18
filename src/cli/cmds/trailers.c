// SPDX-License-Identifier: MIT
/* The commands of trailers, on commits of the series or on the draft. */
#include "cli/cmds/trailers.h"
#include "ops/trailer.h"
#include "ops/people.h"
#include "cli/args.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What a command did, from msg, and its exit status from rc. */
static int said(int rc, const char *pre, struct strbuf *msg)
{
	if (!rc)
		printf("%s%s\n", pre, sb_str(msg));
	sb_release(msg);
	return rc ? -1 : 0;
}

/* signoff: your Signed-off-by on the commits of the series without it. */
int cmd_signoff(struct repo *r, int argc, char **argv)
{
	const struct opt opts[] = { { NULL, NULL, NULL, NULL } };
	static const char u[] = "signoff [<base>]";
	struct strbuf msg = STRBUF_INIT;
	const char *pos[1] = { NULL };
	int np, rc;

	np = parse_args(r, argc, argv, opts, pos, 1, u);
	if (np < 0)
		return -1;
	rc = series_signoff(r, np ? pos[0] : NULL, &msg);
	return said(rc, "", &msg);
}

/*
 * trailer: a trailer of the menu's kinds on the message being written or
 * on commits.
 */
int cmd_trailer(struct repo *r, int argc, char **argv)
{
	static const char u[] = "trailer [-v <value>] (--draft <kind> | <kind> "
				"<commit>...)";
	struct strbuf msg = STRBUF_INIT;
	const char *pos[65] = { NULL };
	struct argv lines = ARGV_INIT;
	const char *value = NULL;
	bool draft = false;
	const struct opt opts[] = {
		{ "--value", "-v", &value, NULL },
		{ "--draft", NULL, NULL, &draft },
		{ NULL, NULL, NULL, NULL },
	};
	int np, rc;

	np = parse_args(r, argc, argv, opts, pos, 65, u);
	if (np < 0)
		return -1;
	if (np < 1 || (draft == (np > 1)))
		return repo_err(r, "usage: git-carve-cli %s", u);
	rc = trailer_lines(r, pos[0], value, &lines);
	if (!rc)
		rc = draft ? draft_add_lines(r, &lines, &msg) :
			     commits_add_lines(r, pos + 1, (size_t)np - 1,
					       &lines, &msg);
	argv_clear(&lines);
	return said(rc, "", &msg);
}

/*
 * trailer-tidy: the trailer blocks of the message being written or of
 * commits in order, --dry-run shows the new blocks only.
 */
int cmd_trailer_tidy(struct repo *r, int argc, char **argv)
{
	static const char u[] = "trailer-tidy [--dry-run] (--draft | "
				"<commit>...)";
	struct strbuf msg = STRBUF_INIT, pv = STRBUF_INIT;
	bool draft = false, dry = false;
	const char *pos[64] = { NULL };
	const struct opt opts[] = {
		{ "--draft", NULL, NULL, &draft },
		{ "--dry-run", "-n", NULL, &dry },
		{ NULL, NULL, NULL, NULL },
	};
	int np, rc;

	np = parse_args(r, argc, argv, opts, pos, 64, u);
	if (np >= 0 && (draft == (np > 0) || (draft && dry)))
		np = repo_err(r, "usage: git-carve-cli %s", u);
	if (np < 0)
		return -1;
	rc = draft ? draft_tidy(r, &msg) :
		     commits_tidy(r, pos, (size_t)np, dry ? &pv : NULL, &msg);
	rc = said(rc, sb_str(&pv), &msg);
	sb_release(&pv);
	return rc;
}

/*
 * trailer-people: you, the authors of the commits given and the people
 * of the trailers in the history.
 */
int cmd_trailer_people(struct repo *r, int argc, char **argv)
{
	static const char u[] = "trailer-people [-n <count>] [<commit>...]";
	int n = TRAILER_PEOPLE_COMMITS, np;
	struct argv people = ARGV_INIT;
	const char *pos[64] = { NULL };
	const char *count = NULL;
	const struct opt opts[] = {
		{ "--count", "-n", &count, NULL },
		{ NULL, NULL, NULL, NULL },
	};
	bool you;
	size_t i;

	np = parse_args(r, argc, argv, opts, pos, 64, u);
	if (np < 0)
		return -1;
	if (count && (parse_int(count, NULL, &n) || n <= 0))
		return repo_err(r, "-n is a number of commits, not '%s'",
				count);
	if (trailer_people(r, (size_t)n, (char *const *)pos, (size_t)np,
			   &people, &you))
		return -1;
	for (i = 0; i < people.n; i++)
		printf("%s%s\n", people.v[i], you && !i ? "  (you)" : "");
	argv_clear(&people);
	return 0;
}
