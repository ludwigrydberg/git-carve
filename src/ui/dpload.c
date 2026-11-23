// SPDX-License-Identifier: MIT
/* Loading a diff pane, with notes for what it leaves out. */
#include "ui/dpload.h"
#include "ui/ui_int.h"
#include "ui/dcache.h"
#include "ui/draw.h"
#include "change/rename.h"
#include "base/spawn.h"
#include "base/catfile.h"
#include "read/diffload.h"
#include "ui/actions/act_stage.h"
#include "ui/msg.h"
#include "ui/state.h"
#include "ui/conflictview.h"
#include "change/copies.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

void dp_clear(struct dpane *dp)
{
	size_t i;

	fdiff_free(dp->fd);
	free(dp->fd);
	dp->fd = NULL;
	dp->nrows = 0;
	dp->nmarked = 0;
	for (i = 0; i < dp->nctext; i++)
		free(dp->ctext[i]);
	free(dp->ctext);
	dp->ctext = NULL;
	dp->nctext = 0;
}

void dp_push(struct dpane *dp, enum row_kind k, size_t h, size_t j,
	     const char *note)
{
	ALLOC_GROW(dp->rows, dp->nrows + 1, dp->arows);
	dp->rows[dp->nrows++] = (struct row){ k, h, j, note, false };
}

/* The old path of a rename of the commit shown, else NULL. */
const char *commit_from(const char *path)
{
	size_t i;

	for (i = 0; path && i < ui.ncfiles; i++)
		if (!strcmp(ui.cfiles[i].path, path))
			return ui.cfiles[i].from;
	return NULL;
}

/* The load in progress, told in the status line once it takes a while. */
static bool load_said;

static void load_progress(void *ctx, size_t bytes)
{
	const char *path = ctx;

	if (bytes >= (1 << 20))
		set_msg(false,
			"loading the diff of %s: %zu MB read "
			"(any key stops it)",
			path, bytes >> 20);
	else
		set_msg(false, "loading the diff of %s (any key stops it)",
			path);
	load_said = true;
	draw();
}

/* "48.2 MB" */
static void human_size(long n, char *buf, size_t len)
{
	if (n >= 1 << 20)
		snprintf(buf, len, "%.1f MB", (double)n / (1 << 20));
	else
		snprintf(buf, len, "%ld KB", (n + 1023) / 1024);
}

/*
 * Why the diff of path is not loaded, as a note into buf, or false. Its
 * name matches carve.skipDiff, or the diff is a whole file (new,
 * untracked, deleted) larger than carve.maxFileSize. Only the size of the
 * file is looked at, never its content. load-diff overrides both.
 */
static bool skip_note(const char *path, bool cached, char *buf, size_t len)
{
	struct strbuf t = STRBUF_INIT, spec = STRBUF_INIT;
	const struct file_status *f;
	char size[32];
	long n = -1;
	size_t i;

	if (ui.force_path && !strcmp(ui.force_path, path))
		return false;
	if (path_matches(path, ui.cfg.skip, ui.cfg.nskip)) {
		keys_subst(&ui.keys,
			   "(not loaded: carve.skipDiff names it; "
			   "{load-diff} loads it, {ignore} ignores the file)",
			   &t, false);
		goto out;
	}
	if (ui.cfg.max_file_size <= 0)
		return false;
	if (ui.path_commit && !cached) {
		for (i = 0; i < ui.ncfiles; i++) {
			if (strcmp(ui.cfiles[i].path, path))
				continue;
			if (ui.cfiles[i].status == 'A')
				sb_addf(&spec, "%s:%s", ui.ccommit, path);
			else if (ui.cfiles[i].status == 'D')
				sb_addf(&spec, "%s^:%s", ui.ccommit, path);
		}
	} else if ((f = cur_fs())) {
		if (!cached && (f->y == '?' || f->y == 'A'))
			n = worktree_size(path);
		else if ((!cached && f->y == 'D') || (cached && f->x == 'A'))
			sb_addf(&spec, ":%s", path);
		else if (cached && f->x == 'D')
			sb_addf(&spec, "HEAD:%s", path);
	}
	if (spec.len)
		n = repo_size(ui.r, spec.buf);
	sb_release(&spec);
	if (n <= ui.cfg.max_file_size)
		return false;
	human_size(n, size, sizeof(size));
	sb_addf(&spec,
		"(a whole file of %s, over carve.maxFileSize: "
		"{load-diff} loads it, {stage} takes the whole file)",
		size);
	keys_subst(&ui.keys, spec.buf, &t, false);
	sb_release(&spec);
out:
	snprintf(buf, len, "%s", t.buf);
	sb_release(&t);
	return true;
}

/* The note for a load stopped early. */
static void stopped_note(struct dpane *dp, enum run_stop stop)
{
	struct strbuf t = STRBUF_INIT, f = STRBUF_INIT;

	if (stop == RUN_LIMIT) {
		dp->too_big = true;
		sb_addf(&f,
			"(diff of more than %ld lines, over "
			"carve.diffLimit; {stage} takes the whole file, "
			"{load-diff} loads it anyway)",
			ui.cfg.diff_limit);
	} else {
		dp->cancelled = true;
		if (dp->fd == NULL && ui.path &&
		    (!ui.stopped_path || strcmp(ui.stopped_path, ui.path))) {
			free(ui.stopped_path);
			ui.stopped_path = xstrdup(ui.path);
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

void dp_push_note(struct dpane *dp, const char *note)
{
	dp_push(dp, R_NOTE, 0, 0, note);
}

bool dp_preview(struct dpane *dp, const char *path, bool cached)
{
	const char *why;
	size_t h, j;

	if (!dcache_get(path, cached, &dp->fd))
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

void dp_load(struct dpane *dp, const char *path, bool cached)
{
	bool forced = path && ui.force_path && !strcmp(ui.force_path, path);
	/* while loading, git stops at the line limit or at a key */
	struct diff_opts lo = ui.dopts;
	enum run_stop stop = RUN_DONE;
	const struct file_status *f;
	const char *from = NULL;
	size_t h;
	int rc;

	lo.lim.max_lines = ui.cfg.diff_limit > 0 && !forced ?
				   (size_t)ui.cfg.diff_limit :
				   0;
	lo.lim.cancel_on_tty = true;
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
	if (!forced && ui.stopped_path && !strcmp(ui.stopped_path, path)) {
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
		if (load_commit_diff_from(
			    ui.r, ui.ccommit ? ui.ccommit : "HEAD", path,
			    commit_from(path), &lo, &dp->fd)) {
			msg_repo_err();
			dp_push(dp, R_NOTE, 0, 0, "(cannot load diff)");
			goto clamp;
		}
		if (stop != RUN_DONE) {
			stopped_note(dp, stop);
			goto clamp;
		}
		if (!dp->fd) {
			dp_push(dp, R_NOTE, 0, 0,
				"(the commit does not change this file)");
			goto clamp;
		}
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
	if (ui.cfg.diff_limit > 0 && !forced) {
		long total = 0;

		for (h = 0; h < dp->fd->nhunks; h++)
			total += (long)dp->fd->hunks[h].nlines;
		if (total > ui.cfg.diff_limit) {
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
		msg_clear();
	load_said = false;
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
