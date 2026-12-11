// SPDX-License-Identifier: MIT
/* The rows of the Files pane, its sections, directories and files, and the filter. */
#include "ui/view/items.h"
#include "ui/ui_int.h"
#include "ui/actions/nav.h"
#include "ui/view/dpload.h"
#include "ui/view/dview.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static bool split_adds(const char *path);

enum sec path_sec(void)
{
	return ui.path_commit ? SEC_COMMIT :
	       ui.path_staged ? SEC_STAGED :
				SEC_UNSTAGED;
}

/* "unstaged", "staged": in messages */
const char *sec_name(enum sec s)
{
	return s == SEC_STAGED ? "staged" :
	       s == SEC_COMMIT ? "commit" :
				 "unstaged";
}

static void push_item(bool header, enum sec sec, size_t fi, size_t dirlen,
		      bool untracked)
{
	ALLOC_GROW(ui.items, ui.nitems + 1, ui.aitems);
	ui.items[ui.nitems++] =
		(struct fitem){ header, sec, fi, dirlen, untracked };
}

/* The path of entry fi of a section. */
static const char *sec_path(enum sec sec, size_t fi)
{
	return sec == SEC_COMMIT ? ui.cfiles[fi].path : ui.fs[fi].path;
}

/* The length of path's directory with its "/", 0 at the top. */
static size_t dir_len(const char *path)
{
	const char *slash = strrchr(path, '/');

	return slash ? (size_t)(slash - path) + 1 : 0;
}

static enum sec sort_sec;

/* By directory, the top first, then by name, for one row per directory. */
static int dir_cmp(const void *pa, const void *pb)
{
	const char *a = sec_path(sort_sec, *(const size_t *)pa);
	const char *b = sec_path(sort_sec, *(const size_t *)pb);
	size_t la = dir_len(a), lb = dir_len(b);
	int c;

	if (!la != !lb)
		return la ? 1 : -1;
	c = strncmp(a, b, la < lb ? la : lb);
	if (c || la == lb)
		return c ? c : strcmp(a + la, b + lb);
	return la < lb ? -1 : 1;
}

/*
 * A section, its row and then its files grouped by directory, each group
 * under a row naming the directory. Files at the top come first, without
 * one. The folded Untracked section has its row only.
 */
static void push_section(enum sec sec, const size_t *fi, size_t n,
			 bool untracked)
{
	size_t *v = xcalloc(n + 1, sizeof(*v)), i;
	const char *last = NULL;
	size_t lastlen = 0;

	if (!n) {
		free(v);
		return;
	}
	memcpy(v, fi, n * sizeof(*v));
	sort_sec = sec;
	qsort(v, n, sizeof(*v), dir_cmp);
	push_item(true, sec, 0, 0, untracked);
	for (i = 0; i < n && (!untracked || untracked_shown()); i++) {
		const char *p = sec_path(sec, v[i]);
		size_t dl = dir_len(p);

		if (dl && (!last || dl != lastlen || strncmp(p, last, dl)))
			push_item(true, sec, v[i], dl, untracked);
		push_item(false, sec, v[i], dl, untracked);
		last = p;
		lastlen = dl;
	}
	free(v);
}

/* Whether a file, or either path of a rename, passes the Files filter. */
static bool filter_match(const char *path, const char *from)
{
	if (!ui.filter || !*ui.filter)
		return true;
	return smart_match(path, strlen(path), ui.filter) ||
	       (from && smart_match(from, strlen(from), ui.filter));
}

void build_items(void)
{
	size_t *fi = xcalloc(ui.nfs + ui.ncfiles + 1, sizeof(*fi));
	size_t i, n;
	int pass;

	ui.nitems = 0;
	/* the commit shown first */
	for (i = 0, n = 0; i < ui.ncfiles; i++)
		if (filter_match(ui.cfiles[i].path, ui.cfiles[i].from))
			fi[n++] = i;
	push_section(SEC_COMMIT, fi, n, false);
	for (pass = 0; pass < 3; pass++) {
		for (i = 0, n = 0; i < ui.nfs; i++) {
			const struct file_status *f = &ui.fs[i];
			bool untracked;

			untracked = f->y == '?' && !f->unmerged &&
				    !(ui.nsfiles && split_adds(f->path));

			if (!filter_match(f->path,
					  f->from_x ? f->from_x : f->from_y))
				continue;
			if (pass == 0 ? fs_staged(f) :
			    pass == 1 ? fs_unstaged(f) && !untracked :
					untracked)
				fi[n++] = i;
		}
		if (pass == 2)
			ui.nuntracked = n;
		push_section(pass == 0 ? SEC_STAGED : SEC_UNSTAGED, fi, n,
			     pass == 2);
	}
	free(fi);
}

/*
 * The files (indexes into fs) of the section sec, or of the Untracked one
 * with untracked, that pass the filter, also when the section is folded.
 */
size_t section_files(enum sec sec, bool untracked, size_t **out)
{
	size_t *v = xcalloc(ui.nfs + 1, sizeof(*v)), i, n = 0;

	for (i = 0; i < ui.nfs; i++) {
		const struct file_status *f = &ui.fs[i];
		bool u = f->y == '?' && !f->unmerged &&
			 !(ui.nsfiles && split_adds(f->path));

		if (!filter_match(f->path, f->from_x ? f->from_x : f->from_y))
			continue;
		if (sec == SEC_STAGED ? fs_staged(f) :
		    untracked	      ? u :
					fs_unstaged(f) && !u)
			v[n++] = i;
	}
	*out = v;
	return n;
}

/* The files that pass the filter (each once, staged and unstaged too). */
size_t filter_count(void)
{
	size_t i, n = 0;

	for (i = 0; i < ui.nfs; i++)
		n += filter_match(ui.fs[i].path, ui.fs[i].from_x ?
							 ui.fs[i].from_x :
							 ui.fs[i].from_y);
	for (i = 0; i < ui.ncfiles; i++)
		n += filter_match(ui.cfiles[i].path, ui.cfiles[i].from);
	return n;
}

/* Whether the Untracked section lists its files, when unfolded or filtered. */
bool untracked_shown(void)
{
	return ui.untracked_open || (ui.filter && *ui.filter);
}

/*
 * Fold (how < 0), unfold (how > 0) or toggle (0) the Untracked section.
 * The cursor stays on its row, which does not move.
 */
void fold_untracked(int how)
{
	bool open = how > 0 || (!how && !ui.untracked_open);

	if (open == ui.untracked_open)
		return;
	ui.untracked_open = open;
	build_items();
}

/* Whether an untracked file's path matches pattern (smart case). */
bool untracked_match(const char *pattern)
{
	size_t i;

	for (i = 0; i < ui.nfs; i++)
		if (ui.fs[i].y == '?' && !ui.fs[i].unmerged &&
		    smart_match(ui.fs[i].path, strlen(ui.fs[i].path), pattern))
			return true;
	return false;
}

/* Whether item k is the Untracked section's row (it folds). */
bool item_is_fold(size_t k)
{
	return k < ui.nitems && ui.items[k].header && ui.items[k].untracked &&
	       !ui.items[k].dirlen;
}

bool item_is_section(size_t k)
{
	return k < ui.nitems && ui.items[k].header && !ui.items[k].dirlen &&
	       ui.items[k].sec != SEC_COMMIT;
}

/* Whether the Files cursor can stop on item k, a file or a section row. */
bool item_stop(size_t k)
{
	return k < ui.nitems && (!ui.items[k].header || item_is_section(k));
}

size_t section_row(enum sec sec, bool untracked)
{
	size_t k;

	for (k = 0; k < ui.nitems; k++)
		if (item_is_section(k) && ui.items[k].sec == sec &&
		    ui.items[k].untracked == untracked)
			return k;
	return (size_t)-1;
}

/* Whether item k is a directory's row (not a section's, not a file). */
bool item_is_dir(size_t k)
{
	return ui.items[k].header && ui.items[k].dirlen;
}

const char *item_path(size_t k)
{
	if (ui.items[k].sec == SEC_COMMIT)
		return ui.cfiles[ui.items[k].fi].path;
	return ui.fs[ui.items[k].fi].path;
}

bool file_place(enum sec sec, size_t *at, size_t *of)
{
	size_t k;

	*at = *of = 0;
	for (k = 0; k < ui.nitems; k++) {
		if (ui.items[k].header || ui.items[k].sec != sec)
			continue;
		(*of)++;
		if (!*at && ui.path && !strcmp(item_path(k), ui.path))
			*at = *of;
	}
	return *at > 0;
}

void select_item(void)
{
	char *old = ui.path;

	ui.dp[0].lead = ui.dp[1].lead = 0;
	ui.path = NULL;
	ui.path_untracked = false;
	ui.path_commit = false;
	if (ui.fcur < ui.nitems && !ui.items[ui.fcur].header &&
	    ui.items[ui.fcur].sec == SEC_COMMIT) {
		ui.path = xstrdup(item_path(ui.fcur));
		ui.path_staged = false;
		ui.path_commit = true;
	} else if (ui.fcur < ui.nitems && !ui.items[ui.fcur].header) {
		const struct file_status *f = &ui.fs[ui.items[ui.fcur].fi];

		ui.path = xstrdup(f->path);
		ui.path_staged = ui.items[ui.fcur].sec == SEC_STAGED;
		ui.path_untracked = f->y == '?';
	}
	/* a new file starts at the left edge */
	if (!old || !ui.path || strcmp(old, ui.path)) {
		ui.dp[0].hscroll = ui.dp[1].hscroll = 0;
		/*
		 * a file whose loading was stopped is tried again when it
		 * is back
		 */
		dp_unstop();
	}
	free(old);
}

/* Whether path is a file the commit being split adds. */
static bool split_adds(const char *path)
{
	size_t i;

	for (i = 0; i < ui.nsfiles; i++)
		if ((ui.sfiles[i].status == 'A' ||
		     ui.sfiles[i].status == 'R') &&
		    !strcmp(ui.sfiles[i].path, path))
			return true;
	return false;
}

size_t stay_place(size_t row, size_t off)
{
	size_t k, last = row;

	for (k = row + 1; k < ui.nitems && !item_is_section(k) &&
			  !(ui.items[k].header && !ui.items[k].dirlen);
	     k++) {
		if (!ui.items[k].header)
			last = k;
		if (k - row >= off && !ui.items[k].header)
			return k;
	}
	return last;
}

void fcur_on_file(void)
{
	size_t k;

	if (ui.fcur >= ui.nitems)
		ui.fcur = ui.nitems ? ui.nitems - 1 : 0;
	for (k = ui.fcur; k < ui.nitems; k++)
		if (!ui.items[k].header) {
			ui.fcur = k;
			return;
		}
	for (k = ui.fcur + 1; k-- > 0;)
		if (k < ui.nitems && !ui.items[k].header) {
			ui.fcur = k;
			return;
		}
	while (ui.fcur + 1 < ui.nitems && !item_stop(ui.fcur))
		ui.fcur++;
	while (ui.fcur > 0 && !item_stop(ui.fcur))
		ui.fcur--;
}

/*
 * Filter the Files list, all files for NULL or "". The list is built again
 * without git, and the cursor stays on its file if it passes, else goes to
 * the first one.
 */
void set_filter(const char *pattern)
{
	char *keep = ui.path ? xstrdup(ui.path) : NULL;
	enum sec keep_sec = path_sec();
	size_t k, found = (size_t)-1;

	free(ui.filter);
	ui.filter = pattern && *pattern ? xstrdup(pattern) : NULL;
	build_items();
	for (k = 0; keep && k < ui.nitems; k++) {
		if (ui.items[k].header || strcmp(item_path(k), keep))
			continue;
		if (found == (size_t)-1 || ui.items[k].sec == keep_sec)
			found = k;
	}
	/* else the first file (not the Untracked row) */
	for (k = 0; found == (size_t)-1 && k < ui.nitems; k++)
		if (!ui.items[k].header)
			found = k;
	ui.fcur = found != (size_t)-1 ? found : 0;
	fcur_on_file();
	/* the view stays where it was where it can (the cursor in it) */
	if (ui.ftop >= ui.nitems || ui.fcur < ui.ftop)
		ui.ftop = 0;
	select_item();
	if (!keep || !ui.path || strcmp(keep, ui.path)) {
		dview_leave();
		diffs_stale();
	}
	free(keep);
}
