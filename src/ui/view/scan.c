// SPDX-License-Identifier: MIT
/* The scan for untracked files, in the background, merged in when it ends. */
#include "ui/view/scan.h"
#include "read/untracked.h"
#include "ui/ui_int.h"
#include "ui/view/sview.h"
#include "change/index.h"
#include "change/rename.h"
#include "base/spawn.h"
#include "base/config.h"
#include "read/diffload.h"
#include "ui/base/msg.h"
#include "ui/view/dpload.h"
#include "ui/view/items.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

bool scan_untracked(void)
{
	size_t i;

	for (i = 0; i < ui.nscan; i++)
		if (ui.scan[i].y == '?')
			return true;
	return false;
}

/*
 * A path the last scan found untracked that got tracked changes after it,
 * which were staged, may be in the index now. Once committed it must not
 * come back as untracked until the next scan, and unstaged again it must.
 * Mark such entries, and the file list asks the index about them. Both
 * lists are sorted by path.
 */
static void mark_scan(void)
{
	size_t i, j = 0;

	for (i = 0; i < ui.nscan; i++) {
		int c = 1;

		if (ui.scan[i].y != '?')
			continue; /* the scan lists tracked changes too */
		while (j < ui.ntracked &&
		       (c = strcmp(ui.tracked[j].path, ui.scan[i].path)) < 0)
			j++;
		if (j < ui.ntracked && !c)
			ui.scan[i].seen_tracked = true;
	}
}

void merge_status(void)
{
	size_t ns = 0, na = 0, i, k, *at;
	struct file_status *scan;
	const char **ask;
	char *stamp;
	bool *in;

	mark_scan();
	/*
	 * The scan without the entries that are in the index by now. Those
	 * the tracked status lists are, and the others are asked once
	 * while the index file stays the same.
	 */
	stamp = repo_index_stamp(ui.r);
	if (!stamp || !ui.scan_ix_stamp || strcmp(stamp, ui.scan_ix_stamp))
		for (i = 0; i < ui.nscan; i++)
			ui.scan[i].ix_known = false;
	free(ui.scan_ix_stamp);
	ui.scan_ix_stamp = stamp;
	scan = xcalloc(ui.nscan + 1, sizeof(*scan));
	ask = xcalloc(ui.nscan + 1, sizeof(*ask));
	at = xcalloc(ui.nscan + 1, sizeof(*at));
	in = xcalloc(ui.nscan + 1, sizeof(*in));
	for (i = 0; i < ui.nscan; i++) {
		struct file_status *f = &ui.scan[i];
		const struct file_status *t;

		if (!f->seen_tracked || f->ix_known)
			continue;
		t = ui.ntracked ? bsearch(f, ui.tracked, ui.ntracked,
					  sizeof(*ui.tracked), status_cmp) :
				  NULL;
		if (t && (t->unmerged || t->x != 'D')) {
			f->ix_known = f->in_index = true;
			continue;
		}
		at[na] = i;
		ask[na++] = f->path;
	}
	/* after a failed git, ask again next time */
	if (paths_in_index(ui.r, ask, na, in))
		na = 0;
	for (k = 0; k < na; k++) {
		ui.scan[at[k]].ix_known = true;
		ui.scan[at[k]].in_index = in[k];
	}
	for (i = 0; i < ui.nscan; i++)
		if (!ui.scan[i].seen_tracked || !ui.scan[i].in_index)
			scan[ns++] = ui.scan[i];
	free(ask);
	free(at);
	free(in);
	free_status(ui.fs, ui.nfs);
	ui.fs = NULL;
	ui.nfs = merge_untracked(ui.tracked, ui.ntracked, scan, ns, &ui.fs);
	free(scan);
	/* renames are one entry each, and a failure only costs the pairing */
	if (!ui.keep_renames) {
		free_renames(ui.rv, ui.nrv);
		ui.rv = NULL;
		ui.nrv = 0;
		if (find_renames(ui.r, ui.fs, ui.nfs, &ui.rv, &ui.nrv)) {
			free_renames(ui.rv, ui.nrv);
			ui.rv = NULL;
			ui.nrv = 0;
		}
	}
	ui.keep_renames = false;
	ui.nfs = apply_renames(ui.fs, ui.nfs, ui.rv, ui.nrv);
	build_items();
}

/*
 * Whether the path of f is untracked in the first n entries of the scan.
 * The scan lists tracked changes too, and a path staged after it is not
 * untracked.
 */
static bool untracked_in_scan(const struct file_status *f, size_t n)
{
	const struct file_status *s =
		n ? bsearch(f, ui.scan, n, sizeof(*ui.scan), status_cmp) : NULL;

	return s && s->y == '?';
}

void newly_untracked(const struct file_status *before, size_t n)
{
	size_t i, nc = 0, alloc = 0, nscan = ui.nscan;
	const char **cand = NULL;
	bool added = false, *in;

	/* both lists are sorted by path */
	for (i = 0; i < n; i++) {
		if (before[i].x != 'A' ||
		    (ui.ntracked && bsearch(&before[i], ui.tracked, ui.ntracked,
					    sizeof(*ui.tracked), status_cmp)) ||
		    untracked_in_scan(&before[i], nscan) ||
		    !path_in_worktree(before[i].path))
			continue;
		ALLOC_GROW(cand, nc + 1, alloc);
		cand[nc++] = before[i].path;
	}
	in = xcalloc(nc + 1, sizeof(*in));
	/* after a failed git nothing is added */
	if (paths_in_index(ui.r, cand, nc, in))
		nc = 0;
	alloc = ui.nscan;
	for (i = 0; i < nc; i++) {
		if (in[i])
			continue;
		ALLOC_GROW(ui.scan, ui.nscan + 1, alloc);
		ui.scan[ui.nscan++] = file_status_untracked(xstrdup(cand[i]));
		added = true;
	}
	if (added)
		qsort(ui.scan, ui.nscan, sizeof(*ui.scan), status_cmp);
	free(in);
	free(cand);
}

/*
 * The untracked scan finished. Merge its result, keeping the selection.
 * Diffs are loaded again only if the selected file changed.
 */
void scan_done(void)
{
	char *keep = ui.path ? xstrdup(ui.path) : NULL;
	bool on_sec = item_is_section(ui.fcur);
	enum sec keep_sec = path_sec();
	bool sec_untracked;
	enum sec sec_was;
	size_t k;

	/* a cursor on a section row stays on that section's row */
	sec_was = on_sec ? ui.items[ui.fcur].sec : SEC_STAGED;
	sec_untracked = on_sec && ui.items[ui.fcur].untracked;

	{
		struct file_status *found;
		size_t nfound;

		if (untracked_scan_take(&ui.uscan, &found, &nfound)) {
			/* the scan failed or was cut short, keep the old list */
			free(keep);
			return;
		}
		free_status(ui.scan, ui.nscan);
		ui.scan = found;
		ui.nscan = nfound;
	}
	{
		/*
		 * with untracked files, show the work tree if the pane
		 * follows it
		 */
		size_t sel = ui.sv.sel;

		sv_follow(ui.ntracked > 0 || scan_untracked());
		if (ui.sv.sel != sel)
			ui.sv.stale = true;
	}
	merge_status();
	for (k = 0; k < ui.nitems; k++) {
		if (!ui.items[k].header && keep &&
		    !strcmp(item_path(k), keep) &&
		    ui.items[k].sec == keep_sec) {
			ui.fcur = k;
			break;
		}
	}
	if (on_sec && section_row(sec_was, sec_untracked) != (size_t)-1)
		ui.fcur = section_row(sec_was, sec_untracked);
	else
		fcur_on_file();
	select_item();
	if (!keep || !ui.path || strcmp(keep, ui.path)) {
		ui.dp[0].cur = ui.dp[0].top = 0;
		ui.dp[1].cur = ui.dp[1].top = 0;
		dp_load(&ui.dp[0], ui.path, false);
		dp_load(&ui.dp[1], ui.path, true);
	}
	free(keep);
}

void start_scan(void)
{
	if (ui.untracked_async && untracked_scan_start(ui.r, &ui.uscan))
		set_msg(true, "%s", sb_str(&ui.r->err));
}
