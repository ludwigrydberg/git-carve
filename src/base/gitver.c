// SPDX-License-Identifier: MIT
#include "base/gitver.h"
#include "base/testpoint.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * The features of a newer git, each with the first version that has it
 * as git carve needs it, and why. off says whether a test flag may switch
 * it off on a newer git, where the fallback must hold as well.
 */
static const struct git_cap_row {
	const char *name;
	int major, minor;
	bool off;
	const char *why;
} caps[GIT_CAPS] = {
	[GIT_DIFF_FILES_ITA] = { "diff-files-ita", 2, 28, true,
				 "git diff-files says that an intent-to-add "
				 "path is new (A), not modified (M). Before, "
				 "ls-files --debug shows its flag "
				 "(base/indexfile.c)" },
	[GIT_APPLY_CACHED_3WAY] = { "apply-cached-3way", 2, 32, true,
				    "git apply takes --cached with --3way, "
				    "to stage again what was staged after an "
				    "operation. Before, a plain apply --cached "
				    "(shared/opstate.c)" },
	[GIT_IDENT_DOT] = { "ident-dot", 2, 42, false,
			    "git keeps a \".\" at the ends of a name, "
			    "which it dropped before. Not switched off, "
			    "since each git writes its own rule "
			    "(base/config.c)" },
	[GIT_REPLAY] = { "replay", 2, 44, true,
			 "git replay makes the commits after a change to "
			 "one without a rebase (ops/movefast.c)" },
	[GIT_MERGE_TREE_STREAM] = { "merge-tree-stream", 2, 49, true,
				    "git merge-tree --stdin answers each "
				    "merge before the end of its input. "
				    "Measured on 2.45.4, 2.47.3 and 2.48.1 "
				    "(it waits for good) against 2.49.1 "
				    "(shared/treeseq.c)" },
	[GIT_REPLAY_REF_ACTION] = { "replay-ref-action", 2, 53, false,
				    "git replay moves the branch itself from "
				    "2.53 unless --ref-action=print, and git "
				    "carve moves it after its checks. Not "
				    "switched off, since without it 2.53 "
				    "would move the branch" },
};

static bool git_at_least(const struct repo *r, int major, int minor);

int parse_git_version(const char *s, int *major, int *minor)
{
	const char *p;

	if (!starts_with(s, "git version "))
		return -1;
	p = s + strlen("git version ");
	if (parse_int(p, &p, major) || *p != '.' ||
	    parse_int(p + 1, NULL, minor))
		return -1;
	return 0;
}

static int check_git_version(struct repo *r)
{
	char *v = git_line(r, "version", NULL);
	int major, minor;

	if (!v)
		return repo_err(r, "cannot run git; is it installed?");
	if (parse_git_version(v, &major, &minor)) {
		repo_err(r, "cannot parse '%s'", v);
		free(v);
		return -1;
	}
	r->git_major = major;
	r->git_minor = minor;
	if (!git_at_least(r, GIT_MIN_MAJOR, GIT_MIN_MINOR)) {
		repo_err(r, "git %d.%d or newer is required (found %s)",
			 GIT_MIN_MAJOR, GIT_MIN_MINOR,
			 v + strlen("git version "));
		free(v);
		return -1;
	}
	free(v);
	return 0;
}

/* The git that posix_spawnp runs, the first executable "git" in PATH. */
static bool which_git(struct strbuf *path, struct stat *st)
{
	const char *p = getenv("PATH"), *colon;

	for (; p && *p; p = colon ? colon + 1 : NULL) {
		size_t n;

		colon = strchr(p, ':');
		n = colon ? (size_t)(colon - p) : strlen(p);
		sb_reset(path);
		if (n)
			sb_addf(path, "%.*s/git", (int)n, p);
		else
			sb_adds(path, "git");
		if (!stat(path->buf, st) && S_ISREG(st->st_mode) &&
		    !access(path->buf, X_OK))
			return true;
		if (!colon)
			break;
	}
	return false;
}

/*
 * The file remembering the git that passed the check, in the user's cache
 * directory ($XDG_CACHE_HOME or ~/.cache), which is made if needed. NULL
 * without either.
 */
static char *version_file(bool make)
{
	const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
	struct strbuf p = STRBUF_INIT;

	if (xdg && *xdg == '/')
		sb_adds(&p, xdg);
	else if (home && *home)
		sb_addf(&p, "%s/.cache", home);
	else
		return NULL;
	if (make)
		mkdir(p.buf, 0777);
	sb_adds(&p, "/git-carve");
	if (make)
		mkdir(p.buf, 0777);
	sb_adds(&p, "/git-version");
	return sb_detach(&p);
}

int check_git_version_cached(struct repo *r)
{
	struct strbuf git = STRBUF_INIT, want = STRBUF_INIT;
	struct strbuf have = STRBUF_INIT;
	char *file = version_file(false);
	struct stat st;
	int rc = 0;

	/*
	 * the same git binary as when it was last checked needs no git
	 * version
	 */
	if (file && which_git(&git, &st)) {
		sb_addf(&want, "%s %lld %lld\n", git.buf,
			(long long)st.st_mtime, (long long)st.st_size);
		/* the line of the git, then its version */
		if (!read_file(file, &have) && have.len > want.len &&
		    !memcmp(have.buf, want.buf, want.len) &&
		    !parse_git_version(have.buf + want.len, &r->git_major,
				       &r->git_minor))
			goto out;
	}
	rc = check_git_version(r);
	if (!rc && want.len) {
		free(file);
		file = version_file(true);
		sb_addf(&want, "git version %d.%d\n", r->git_major,
			r->git_minor);
		if (file)
			write_file(file, want.buf, want.len);
	}
out:
	free(file);
	sb_release(&git);
	sb_release(&want);
	sb_release(&have);
	return rc;
}

static bool git_at_least(const struct repo *r, int major, int minor)
{
	return r->git_major > major ||
	       (r->git_major == major && r->git_minor >= minor);
}

bool git_can(const struct repo *r, enum git_cap cap)
{
	const struct git_cap_row *c = &caps[cap];
	char flag[64];

	snprintf(flag, sizeof(flag), "no-cap-%s", c->name);
	if (c->off && test_flag(flag))
		return false;
	return git_at_least(r, c->major, c->minor);
}

int git_caps_describe(struct repo *r, struct strbuf *out)
{
	size_t i;

	/* the version is read before the minimum is checked */
	if (check_git_version(r) && !r->git_major)
		return -1;
	sb_addf(out, "git %d.%d\n", r->git_major, r->git_minor);
	for (i = 0; i < GIT_CAPS; i++)
		sb_addf(out, "  %-18s from %d.%-3d %s\n", caps[i].name,
			caps[i].major, caps[i].minor,
			git_can(r, (enum git_cap)i) ? "yes" : "no");
	return 0;
}
