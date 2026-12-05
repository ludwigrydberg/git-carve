// SPDX-License-Identifier: MIT
/*
 * git carve install-vim: a link from a Vim package to the plugin that
 * came with git carve (make install-share, or a package such as the
 * Homebrew formula), so an upgrade of git carve updates the plugin too.
 */
#include "ui/vimlink.h"
#include "base/util.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef CARVE_DATADIR
#define CARVE_DATADIR "/usr/local/share/git-carve"
#endif

/* Where the plugin is: $GIT_CARVE_DATADIR/vim, else the one built in. */
static void plugin_dir(struct strbuf *out)
{
	const char *d = getenv("GIT_CARVE_DATADIR");

	sb_addf(out, "%s/vim", d && *d ? d : CARVE_DATADIR);
}

/* The link, path or else ~/.vim/pack/git-carve/start/carve. */
static int link_path(const char *path, struct strbuf *out)
{
	const char *home = getenv("HOME");

	if (path) {
		sb_adds(out, path);
		return 0;
	}
	if (!home || !*home) {
		fprintf(stderr, "git-carve: HOME is not set, give the path\n");
		return -1;
	}
	sb_addf(out, "%s/.vim/pack/git-carve/start/carve", home);
	return 0;
}

/* Whether dir holds the plugin. */
static bool has_plugin(const char *dir)
{
	struct strbuf p = STRBUF_INIT;
	struct stat st;
	bool ok;

	sb_addf(&p, "%s/plugin/carve.vim", dir);
	ok = !stat(p.buf, &st) && S_ISREG(st.st_mode);
	sb_release(&p);
	return ok;
}

/* The parents of path made, as mkdir -p. */
static int link_parents(const char *path)
{
	char *p = xstrdup(path), *s;
	int rc = 0;

	for (s = strchr(p + 1, '/'); s && !rc; s = strchr(s + 1, '/')) {
		*s = '\0';
		if (mkdir(p, 0777) && errno != EEXIST)
			rc = -1;
		*s = '/';
	}
	if (rc)
		fprintf(stderr, "git-carve: cannot make %s: %s\n", p,
			strerror(errno));
	free(p);
	return rc;
}

/*
 * What is at link now: 0 nothing or a link of ours, -1 something else
 * (said). A link of ours points to a plugin, or to nothing any more (an
 * old version gone).
 */
static int ours(const char *link)
{
	char to[PATH_MAX];
	struct stat st;
	ssize_t n;

	if (lstat(link, &st))
		return 0;
	if (S_ISLNK(st.st_mode)) {
		n = readlink(link, to, sizeof(to) - 1);
		if (n >= 0) {
			to[n] = '\0';
			if (has_plugin(to) || stat(to, &st))
				return 0;
		}
	}
	if (S_ISDIR(st.st_mode) && has_plugin(link))
		fprintf(stderr,
			"git-carve: %s holds a plugin installed from a checkout, "
			"remove it first (make uninstall-vim)\n",
			link);
	else
		fprintf(stderr,
			"git-carve: %s is in the way and is not the plugin's "
			"link, nothing changed\n",
			link);
	return -1;
}

int install_vim(const char *path)
{
	struct strbuf dir = STRBUF_INIT, link = STRBUF_INIT;
	int rc = -1;

	plugin_dir(&dir);
	if (!has_plugin(dir.buf)) {
		fprintf(stderr,
			"git-carve: no Vim plugin in %s (make install-share "
			"puts it there)\n",
			dir.buf);
		goto out;
	}
	if (link_path(path, &link) || ours(link.buf) || link_parents(link.buf))
		goto out;
	if ((unlink(link.buf) && errno != ENOENT) ||
	    symlink(dir.buf, link.buf)) {
		fprintf(stderr, "git-carve: cannot link %s: %s\n", link.buf,
			strerror(errno));
		goto out;
	}
	printf("linked %s to %s\n", link.buf, dir.buf);
	rc = 0;
out:
	sb_release(&dir);
	sb_release(&link);
	return rc;
}

int uninstall_vim(const char *path)
{
	struct strbuf link = STRBUF_INIT;
	struct stat st;
	int rc = -1;

	if (link_path(path, &link))
		goto out;
	if (lstat(link.buf, &st)) {
		printf("no link at %s\n", link.buf);
		rc = 0;
		goto out;
	}
	if (ours(link.buf))
		goto out;
	if (unlink(link.buf)) {
		fprintf(stderr, "git-carve: cannot remove %s: %s\n", link.buf,
			strerror(errno));
		goto out;
	}
	printf("removed %s\n", link.buf);
	rc = 0;
out:
	sb_release(&link);
	return rc;
}
