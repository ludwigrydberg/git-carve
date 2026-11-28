// SPDX-License-Identifier: MIT
#include "read/untracked.h"
#include "base/config.h"

#include <strings.h>
#include <string.h>

bool untracked_wanted(struct repo *r)
{
	const char *u = repo_config(r, "carve.untrackedFiles");

	/* async, the default, scans in the background, and no never scans */
	return !u || strcmp(u, "no");
}

static bool is_on(const char *v)
{
	return v && *v && strcasecmp(v, "false") && strcasecmp(v, "no") &&
	       strcmp(v, "0") && strcasecmp(v, "off");
}

/*
 * Whether git's status has a cache for untracked files to use here
 * (core.untrackedCache, or core.fsmonitor, which keeps it fresh). Without
 * one, status walks the same directories as ls-files and also refreshes
 * the index, which after a reset of a kernel tree is 1.5 s more.
 */
static bool untracked_cached(struct repo *r)
{
	return is_on(repo_config(r, "core.untrackedCache")) ||
	       is_on(repo_config(r, "core.fsmonitor"));
}

int untracked_scan_start(struct repo *r, struct untracked_scan *s)
{
	struct argv a = ARGV_INIT;
	int rc;

	untracked_scan_stop(s);
	s->lsfiles = !untracked_cached(r);
	if (s->lsfiles)
		/* the untracked files only, as status lists them */
		argv_pushl(&a, "--no-optional-locks", GIT_PLAIN, "ls-files",
			   "-z", "-o", "--exclude-standard", NULL);
	else
		status_args(&a, true);
	rc = bg_start(&s->bg, &a);
	s->started = !rc;
	argv_clear(&a);
	return rc ? repo_err(r, "cannot start the untracked-file scan") : 0;
}

int untracked_scan_pump(struct untracked_scan *s)
{
	return bg_running(&s->bg) ? bg_pump(&s->bg) : 1;
}

int untracked_scan_take(struct untracked_scan *s, struct file_status **out,
			size_t *n)
{
	int rc = 0;

	*out = NULL;
	*n = 0;
	if (s->bg.status != 0)
		rc = -1;
	else if (s->lsfiles)
		*n = parse_untracked(sb_str(&s->bg.out), s->bg.out.len, out);
	else
		*n = parse_status(sb_str(&s->bg.out), s->bg.out.len, out);
	untracked_scan_stop(s);
	return rc;
}

void untracked_scan_stop(struct untracked_scan *s)
{
	bg_stop(&s->bg);
	s->started = false;
}
