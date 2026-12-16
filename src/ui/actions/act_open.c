// SPDX-License-Identifier: MIT
/*
 * E: the whole work-tree file in $EDITOR, from a diff at the cursor's line
 * and from the Series pane from a list of the commit's files. A commit's
 * line is followed to the work tree.
 */
#include "ui/actions/act_open.h"
#include "ui/actions/act_edit.h"
#include "ui/actions/overlay.h"
#include "ui/base/msg.h"
#include "ui/base/term.h"
#include "ui/view/state.h"
#include "ui/view/focus.h"
#include "base/config.h"
#include "read/diffload.h"
#include "read/linemap.h"
#include "shared/cdiff.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* path in $EDITOR at line, the views loaded again after. */
static void open_at(const char *path, int line, bool moved)
{
	int rc;

	suspend_curses();
	rc = run_editor(ui.r, path, line);
	resume_curses();
	reload();
	if (rc)
		msg_repo_err();
	else if (moved)
		set_msg(false, "%s", PLACE_MOVED_MSG);
}

/*
 * path of commit at line, or with 0 the first line fd changes (loaded for
 * NULL), where that is in the work tree.
 */
static void open_commit_file(const char *commit, const char *path, int line,
			     const struct fdiff *fd)
{
	struct strbuf note = STRBUF_INIT;
	struct fdiff *own = NULL;
	struct wt_place p;
	int rc = 0;

	if (!line && !fd)
		rc = load_commit_path_diff(ui.r, commit, path, NULL, &own,
					   &note);
	if (!rc && !line)
		line = fdiff_first_line(fd ? fd : own);
	if (!rc)
		rc = worktree_place(ui.r, commit, path, line, &p);
	if (!rc) {
		open_at(p.path, p.line, p.moved);
		free(p.path);
	} else {
		msg_repo_err();
	}
	if (own)
		fdiff_free(own);
	free(own);
	sb_release(&note);
}

/* A work-tree file at the first line it changes, staged or not. */
static void open_changed_file(const char *path)
{
	int line;

	if (worktree_first_line(ui.r, path, &line))
		msg_repo_err();
	else
		open_at(path, line, false);
}

/* The commit's files (ui.cfiles), or the changed files, to choose from. */
static char **file_lines(size_t *n)
{
	struct strbuf sb = STRBUF_INIT;
	char **lines;
	size_t i;

	*n = ui.ccommit ? ui.ncfiles : ui.nfs;
	lines = xcalloc(*n + 1, sizeof(*lines));
	for (i = 0; i < *n; i++) {
		sb_reset(&sb);
		if (ui.ccommit && ui.cfiles[i].from)
			sb_addf(&sb, "%c %s -> %s", ui.cfiles[i].status,
				ui.cfiles[i].from, ui.cfiles[i].path);
		else if (ui.ccommit)
			sb_addf(&sb, "%c %s", ui.cfiles[i].status,
				ui.cfiles[i].path);
		else
			sb_addf(&sb, "%c%c %s", ui.fs[i].x, ui.fs[i].y,
				ui.fs[i].path);
		lines[i] = xstrdup(sb_str(&sb));
	}
	sb_release(&sb);
	return lines;
}

/* E in the Series pane: one file of the commit, or of the work tree. */
static void open_from_series(void)
{
	char title[120];
	long pick = 0;
	char **lines;
	size_t n, i;

	lines = file_lines(&n);
	snprintf(title, sizeof(title), "Open a file of %s whole",
		 ui.ccommit ? "the commit" : "the work tree");
	if (!n)
		set_msg(false, "no files");
	else if (n > 1)
		pick = pick_filtered(title, lines, n, false);
	for (i = 0; i < n; i++)
		free(lines[i]);
	free(lines);
	if (!n || pick < 0)
		return;
	if (!ui.ccommit)
		open_changed_file(ui.fs[pick].path);
	else if (ui.cfiles[pick].status == 'D')
		set_msg(false, "the commit deletes %s", ui.cfiles[pick].path);
	else
		open_commit_file(ui.ccommit, ui.cfiles[pick].path, 0, NULL);
}

void act_open_whole(void)
{
	const struct dpane *dp = active_dp();

	if (ui.active == P_SERIES) {
		open_from_series();
		return;
	}
	if (!ui.path) {
		set_msg(true, "no file selected");
		return;
	}
	/* a commit's file, from its diff or from Files */
	if (ui.ccommit && (ui.path_commit || (dp && dp->commit))) {
		if (dp && dp->commit && dp->fd)
			open_commit_file(ui.ccommit, ui.path,
					 dp_cursor_line(dp), dp->fd);
		else
			open_commit_file(ui.ccommit, ui.path, 0,
					 ui.dp[0].commit ? ui.dp[0].fd : NULL);
		return;
	}
	act_open_file();
}
