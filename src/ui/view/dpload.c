// SPDX-License-Identifier: MIT
/* Loading a diff pane, with notes for what it leaves out. */
#include "ui/view/dpload.h"
#include "ui/view/dview.h"
#include "ui/ui_int.h"
#include "ui/view/dcache.h"
#include "ui/view/ccache.h"
#include "change/rename.h"
#include "base/spawn.h"
#include "base/catfile.h"
#include "read/diffload.h"
#include "ui/base/input.h"
#include "ui/base/msg.h"
#include "ui/view/conflictview.h"
#include "change/copies.h"
#include "ui/view/filestat.h"
#include "ui/view/dprows.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* The old path of a rename of the commit shown, else NULL. */
const char *commit_from(const char *path)
{
	size_t i;

	for (i = 0; path && i < ui.ncfiles; i++)
		if (!strcmp(ui.cfiles[i].path, path))
			return ui.cfiles[i].from;
	return NULL;
}

/*
 * The load in progress, told in the status line once it takes a while,
 * and the message it took the place of, which comes back after it.
 */
static bool load_said;
static struct ui_msg load_hid;

static void load_progress(void *ctx, size_t bytes)
{
	const char *path = ctx;

	if (!load_said)
		load_hid = ui.msg;

	if (bytes >= (1 << 20))
		set_msg(false,
			"loading the diff of %s: %zu MB read "
			"(Esc or moving on stops it)",
			path, bytes >> 20);
	else
		set_msg(false,
			"loading the diff of %s (Esc or moving on stops it)",
			path);
	load_said = true;
	if (ui.redraw)
		ui.redraw();
}

/*
 * Why the diff of path is not loaded, as a note into buf, or false. Its
 * name matches carve.skipDiff, or the diff is a whole file (new,
 * untracked, deleted) larger than carve.maxFileSize. Only the size of the
 * file is looked at, never its content. load-diff overrides both.
 */
static bool skip_note(const char *path, bool cached, char *buf, size_t len)
{
	struct strbuf t = STRBUF_INIT, note = STRBUF_INIT;
	const struct file_status *f;
	long n = -1;
	size_t i;

	if (ui.force_path && !strcmp(ui.force_path, path))
		return false;
	if (path_matches(path, ui.cfg.lim.skip, ui.cfg.lim.nskip)) {
		/* the name says it, no size needed */
	} else if (ui.cfg.lim.file_size <= 0) {
		return false;
	} else if (ui.path_commit && !cached) {
		for (i = 0; i < ui.ncfiles; i++) {
			struct strbuf spec = STRBUF_INIT;

			if (strcmp(ui.cfiles[i].path, path))
				continue;
			if (ui.cfiles[i].status == 'A')
				sb_addf(&spec, "%s:%s", ui.ccommit, path);
			else if (ui.cfiles[i].status == 'D')
				sb_addf(&spec, "%s^:%s", ui.ccommit, path);
			if (spec.len)
				n = repo_size(ui.r, spec.buf);
			sb_release(&spec);
		}
	} else if ((f = cur_fs())) {
		n = whole_file_size(ui.r, path, f->x, f->y, cached);
	}
	if (!diff_skip_note(&ui.cfg.lim, path, n, &note)) {
		sb_release(&note);
		return false;
	}
	keys_subst(&ui.keys, note.buf, &t, false);
	snprintf(buf, len, "%s", t.buf);
	sb_release(&t);
	sb_release(&note);
	return true;
}

/* The commit whose diff the pane shows, "" for the work tree. */
static const char *view_of(bool cached)
{
	if (!ui.path_commit || cached)
		return "";
	return ui.ccommit ? ui.ccommit : "HEAD";
}

/* Whether a key stopped the loading of path in this view. */
static bool stopped_here(const char *path, bool cached)
{
	return ui.stopped_path && !strcmp(ui.stopped_path, path) &&
	       !strcmp(ui.stopped_in, view_of(cached));
}

void dp_unstop(void)
{
	free(ui.stopped_path);
	free(ui.stopped_in);
	ui.stopped_path = ui.stopped_in = NULL;
}

/* The note for a load stopped early. */
static void stopped_note(struct dpane *dp, enum run_stop stop)
{
	struct strbuf t = STRBUF_INIT, f = STRBUF_INIT;

	if (stop == RUN_LIMIT) {
		dp->too_big = true;
		diff_limit_note(&ui.cfg.lim, &f);
	} else {
		dp->cancelled = true;
		if (dp->fd == NULL && ui.path) {
			char *p = xstrdup(ui.path);

			dp_unstop();
			ui.stopped_path = p;
			ui.stopped_in = xstrdup(view_of(dp->cached));
		}
		sb_adds(&f, "(loading stopped by a key: {load-diff} loads it)");
		ui.stopped_by_key = true;
	}
	keys_subst(&ui.keys, f.buf, &t, false);
	snprintf(dp->big_note, sizeof(dp->big_note), "%s", t.buf);
	dp_push(dp, R_NOTE, 0, 0, dp->big_note);
	sb_release(&t);
	sb_release(&f);
}

/*
 * The rows of dp's diff of path. Those are a conflict's own, or the hunks
 * and lines with the notes that go with them, such as a copy or no line
 * operations.
 */
static void dp_rows(struct dpane *dp, const char *path, bool cached,
		    bool renamed)
{
	const char *why;
	size_t h, j;

	if (dp->fd->combined && !cached) {
		conflict_rows(dp, path);
		return;
	}
	if (dp->fd->is_new && !renamed && !dp->commit) {
		/*
		 * an exact copy of a file in HEAD is still a new file,
		 * with a note
		 */
		char *c = copy_source(ui.r, path, cached, dp->fd);

		if (c) {
			struct strbuf sb = STRBUF_INIT;

			sb_addf(&sb, "(new file, a copy of %s)", c);
			dp_push(dp, R_NOTE, 0, CROW_NOTE,
				ctext_add(dp, sb_detach(&sb)));
			free(c);
		}
	}
	if (!fdiff_line_ops(dp->fd, &why))
		dp_push(dp, R_NOTE, 0, 0, why);
	for (h = 0; h < dp->fd->nhunks; h++) {
		dp_push(dp, R_HUNK, h, 0, NULL);
		for (j = 0; j < dp->fd->hunks[h].nlines; j++)
			dp_push(dp, R_LINE, h, j, NULL);
	}
}

bool dp_preview(struct dpane *dp, const char *path, bool cached)
{
	const char *why;
	size_t h, j;

	if (ui.path_commit && !cached ? !ccache_get(path, NULL, &dp->fd) :
					!dcache_get(path, cached, &dp->fd))
		return false;
	if (dp->fd->combined) {
		dp_push(dp, R_NOTE, 0, 0, "(conflicts)");
		return true;
	}
	if (!fdiff_line_ops(dp->fd, &why))
		dp_push(dp, R_NOTE, 0, 0, why);
	for (h = 0; h < dp->fd->nhunks; h++) {
		dp_push(dp, R_HUNK, h, 0, NULL);
		for (j = 0; j < dp->fd->hunks[h].nlines; j++)
			dp_push(dp, R_LINE, h, j, NULL);
	}
	return true;
}

/*
 * The diff of path in the commit shown, from the commit's diff loaded once
 * or else by itself. Nonzero with a note in its place.
 */
static int load_commit_rows(struct dpane *dp, const char *path,
			    const struct diff_opts *lo)
{
	enum run_stop *stop = lo->lim.stopped;

	if (ccache_get(path, lo, &dp->fd))
		return 0;
	if (*stop == RUN_DONE &&
	    load_commit_diff_from(ui.r, ui.ccommit ? ui.ccommit : "HEAD", path,
				  commit_from(path), lo, &dp->fd)) {
		msg_repo_err();
		dp_push(dp, R_NOTE, 0, 0, "(cannot load diff)");
		return -1;
	}
	if (*stop != RUN_DONE) {
		stopped_note(dp, *stop);
		return -1;
	}
	if (!dp->fd) {
		dp_push(dp, R_NOTE, 0, 0,
			"(the commit does not change this file)");
		return -1;
	}
	return 0;
}

/*
 * Beside a commit's diff the Staged pane shows the file in the work tree,
 * and a file the status does not list has nothing staged. Then the pane
 * says so without git.
 */
static bool nothing_staged(struct dpane *dp, const char *path)
{
	size_t i;

	if (ui.status_stale)
		return false;
	for (i = 0; i < ui.nfs; i++)
		if (!strcmp(ui.fs[i].path, path))
			return false;
	if (!status_still())
		return false;
	dp->letter = ' ';
	dp_push(dp, R_NOTE, 0, 0, "(no staged changes)");
	return true;
}

static void load_rows(struct dpane *dp, const char *path, bool cached)
{
	bool forced = path && ui.force_path && !strcmp(ui.force_path, path);
	/* while loading, git stops at the line limit or at a key */
	struct diff_opts lo = ui.dopts;
	enum run_stop stop = RUN_DONE;
	const struct file_status *f;
	const char *from = NULL;
	size_t h;
	int rc;

	lo.lim.max_lines =
		ui.cfg.lim.lines > 0 && !forced ? (size_t)ui.cfg.lim.lines : 0;
	/* only moving on stops a load moved to, never an action's reload */
	lo.lim.cancel_on_tty = !ui.in_action;
	lo.lim.key_stops = key_stops_load;
	lo.lim.progress = load_progress;
	lo.lim.progress_ctx = (void *)path;
	lo.lim.stopped = &stop;
	dp_clear(dp);
	dp->cached = cached;
	dp->too_big = false;
	dp->cancelled = false;
	dp->commit = false;
	dp->letter = 0;
	if (!path) {
		dp_push(dp, R_NOTE, 0, 0, "(no file selected)");
		goto clamp;
	}
	if (!forced && stopped_here(path, cached)) {
		stopped_note(dp, RUN_CANCELLED);
		goto clamp;
	}
	/* the commit's diff of the file, titled as one also when not loaded */
	dp->commit = ui.path_commit && !cached;
	if (skip_note(path, cached, dp->big_note, sizeof(dp->big_note))) {
		dp->too_big = true;
		dp_push(dp, R_NOTE, 0, 0, dp->big_note);
		goto clamp;
	}
	if (ui.path_commit && !cached) {
		if (load_commit_rows(dp, path, &lo))
			goto clamp;
		goto rows;
	}
	/*
	 * An untracked file just deleted (discarded) is listed until the
	 * background scan comes back, which is not an error.
	 */
	if (ui.path_untracked && !path_in_worktree(path)) {
		dp_push(dp, R_NOTE, 0, 0,
			cached ? "(no staged changes)" : "(deleted)");
		goto clamp;
	}
	if (ui.path_commit && cached && nothing_staged(dp, path))
		goto clamp;
	f = cur_fs();
	from = !f ? NULL : cached ? f->from_x : f->from_y;
	/*
	 * What the status just read says, unless a command changed the
	 * file since (reload_path loads the diffs to learn its status):
	 * nothing staged, nothing unstaged, untracked, tracked
	 */
	if (f && !ui.status_stale && !f->unmerged && !from &&
	    (cached ? f->x == ' ' : f->y == ' ') && status_still()) {
		dp->letter = ' ';
		dp_push(dp, R_NOTE, 0, 0,
			cached ? "(no staged changes)" :
				 "(no unstaged changes)");
		goto clamp;
	}
	lo.untracked = f && !ui.status_stale && f->y == '?';
	lo.in_index = f && f->y != '?' && f->x != 'D';
	/* a rename's content changes, as a diff of the new path */
	if (from) {
		rc = cached ? staged_rename_diff(ui.r, from, path, &lo,
						 &dp->fd) :
			      rename_diff(ui.r, from, path, &lo, &dp->fd);
	} else if (!lo.untracked && !ui.status_stale &&
		   dcache_get(path, cached, &dp->fd)) {
		rc = 0; /* from the diff cache, no git */
	} else {
		time_t since = time(NULL);

		rc = load_diff_opts(ui.r, path, cached, &lo, &dp->fd);
		if (!rc && stop == RUN_DONE && !lo.untracked &&
		    !ui.status_stale)
			dcache_put(path, cached, dp->fd, since);
	}
	if (rc) {
		msg_repo_err();
		dp_push(dp, R_NOTE, 0, 0, "(cannot load diff)");
		goto clamp;
	}
	if (stop != RUN_DONE) {
		stopped_note(dp, stop);
		goto clamp;
	}
	if (!from)
		dp->letter = !dp->fd		? ' ' :
			     dp->fd->is_new	? 'A' :
			     dp->fd->is_deleted ? 'D' :
						  'M';
	if (!dp->fd) {
		if (from)
			dp_push(dp, R_NOTE, 0, 0,
				cached ?
					"(renamed, no content changes: Enter in "
					"Files unstages both halves)" :
					"(renamed, no content changes: Space "
					"stages the move)");
		else
			dp_push(dp, R_NOTE, 0, 0,
				cached ? "(no staged changes)" :
					 "(no unstaged changes)");
		goto clamp;
	}
rows:
	if (ui.cfg.lim.lines > 0 && !forced) {
		long total = 0;

		for (h = 0; h < dp->fd->nhunks; h++)
			total += (long)dp->fd->hunks[h].nlines;
		if (total > ui.cfg.lim.lines) {
			fdiff_free(dp->fd);
			free(dp->fd);
			dp->fd = NULL;
			stopped_note(dp, RUN_LIMIT);
			goto clamp;
		}
	}
	dp_rows(dp, path, cached, from != NULL);
clamp:
	if (dp->cur >= dp->nrows)
		dp->cur = dp->nrows ? dp->nrows - 1 : 0;
	if (dp->anchor >= dp->nrows)
		dp->anchor = dp->cur;
	if (load_said && starts_with(ui.msg.text, "loading the diff of"))
		ui.msg = load_hid;
	load_said = false;
}

/* The view keeps its place in the file across the reload (dview.c). */
void dp_load(struct dpane *dp, const char *path, bool cached)
{
	dview_before(dp);
	load_rows(dp, path, cached);
	dview_after(dp, path, cached);
}

void diffs_stale(void)
{
	int i;

	for (i = 0; i < 2; i++) {
		dp_clear(&ui.dp[i]);
		dp_push(&ui.dp[i], R_NOTE, 0, 0, "...");
	}
	ui.diff_stale = true;
}

void diffs_load(void)
{
	if (!ui.diff_stale)
		return;
	ui.diff_stale = false;
	dp_load(&ui.dp[0], ui.path, false);
	dp_load(&ui.dp[1], ui.path, true);
}
