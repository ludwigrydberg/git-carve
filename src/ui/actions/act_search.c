// SPDX-License-Identifier: MIT
/* Search across all changed files, the filter and the jump to a line. */
#include "ui/actions/act_search.h"
#include "ui/ui_int.h"
#include "ui/view/dcache.h"
#include "ui/draw/draw.h"
#include "ui/view/state.h"
#include "ui/base/term.h"
#include "base/spawn.h"
#include "read/diffload.h"
#include "read/diffscan.h"
#include "read/selection.h"
#include "ui/actions/act_edit.h"
#include "ui/base/msg.h"
#include "ui/actions/nav.h"
#include "ui/view/conflictview.h"
#include "ui/view/dpload.h"
#include "ui/view/items.h"
#include "ui/base/paint.h"
#include "ui/view/focus.h"
#include "ui/actions/overlay.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NOT_FOUND_MSG "not found in any %s diff: %s"

void act_goto(void)
{
	struct dpane *dp;
	bool old = false;
	char buf[256];
	const char *p;
	size_t i;
	int n;

	if (!prompt(":", buf, sizeof(buf)))
		return;
	/* :s/a/b/ and :%s/a/b/ replace, anything else is a line */
	if ((buf[0] == 's' && buf[1] && !isalnum((unsigned char)buf[1])) ||
	    (buf[0] == '%' && buf[1] == 's')) {
		act_substitute(buf);
		return;
	}
	if (ui.active == P_FILES)
		ui.active = P_UNSTAGED;
	dp = active_dp();
	/*
	 * the same forms as CLI selections, n12, o12, new:12, old:12, and
	 * a bare number for the new side
	 */
	p = buf;
	sel_side(&p, &old);
	if (parse_int(p, &p, &n) || *p) {
		set_miss("not a line: %s (use N, nN or oN)", buf);
		return;
	}
	for (i = 0; dp->fd && i < dp->nrows; i++) {
		const struct row *rw = &dp->rows[i];
		const struct dline *d;

		if (rw->kind != R_LINE)
			continue;
		d = &dp->fd->hunks[rw->h].lines[rw->j];
		if ((old ? d->old_no : d->new_no) == n) {
			dp->cur = i;
			return;
		}
	}
	set_miss("%c%d is not in the diff", old ? 'o' : 'n', n);
}

/* A row a search looks at, a diff line or a line of a conflict. */
static bool row_searchable(const struct row *rw)
{
	return rw->kind == R_LINE ||
	       (rw->kind == R_NOTE && rw->j != CROW_NOTE && rw->j != CROW_HEAD);
}

static bool row_matches(const struct dpane *dp, size_t i, const char *pat)
{
	const struct row *rw = &dp->rows[i];
	const struct dline *d;

	/* the lines of conflicts are searchable too (not their headings) */
	if (rw->kind == R_NOTE && row_searchable(rw))
		return smart_match(rw->note, strlen(rw->note), pat);
	if (rw->kind != R_LINE)
		return false;
	d = &dp->fd->hunks[rw->h].lines[rw->j];
	return smart_match(d->text, d->len, pat);
}

void hits_clear(void)
{
	size_t i;

	for (i = 0; i < ui.nhits; i++) {
		free(ui.hits[i].path);
		free(ui.hits[i].text);
	}
	free(ui.hits);
	ui.hits = NULL;
	ui.nhits = 0;
	ui.hits_valid = false;
}

/* Hits in the conflict views of the unmerged files (not in git diff). */
static void conflict_hits(void)
{
	size_t f, alloc = ui.nhits;

	for (f = 0; f < ui.nfs; f++) {
		size_t n, i, seq = 0;
		struct crow *v;

		if (!ui.fs[f].unmerged)
			continue;
		n = conflict_view(&ui.cnums, ui.fs[f].path, &v);
		for (i = 0; i < n; i++) {
			struct hit *k;

			if (v[i].style == CROW_NOTE || v[i].style == CROW_HEAD)
				continue;
			seq++;
			if (!smart_match(v[i].text, strlen(v[i].text),
					 ui.search))
				continue;
			ALLOC_GROW(ui.hits, ui.nhits + 1, alloc);
			k = &ui.hits[ui.nhits++];
			k->path = xstrdup(ui.fs[f].path);
			k->seq = seq - 1;
			k->conflict = v[i].num;
			k->op = 'c';
			k->old_no = k->new_no = 0;
			k->text = xstrdup(v[i].text);
		}
		crows_free(v, n);
	}
}

/* Hits in file order, and in each file in the order of its rows. */
static int hit_cmp(const void *a, const void *b)
{
	const struct hit *x = a, *y = b;
	int c;

	c = strcmp(x->path, y->path);

	if (c)
		return c;
	return x->seq < y->seq ? -1 : x->seq > y->seq;
}

/* The lines of one file's diff that match ui.search, as hits. */
static void file_hits(const struct fdiff *fd, void *ctx)
{
	const char *path = fd->new_path ? fd->new_path : fd->old_path;
	size_t seq = 0, alloc = ui.nhits, h, j;

	(void)ctx;
	if (!path || !fdiff_line_ops(fd, NULL))
		return;
	for (h = 0; h < fd->nhunks; h++) {
		for (j = 0; j < fd->hunks[h].nlines; j++, seq++) {
			const struct dline *d = &fd->hunks[h].lines[j];
			struct hit *k;

			if (!smart_match(d->text, d->len, ui.search))
				continue;
			ALLOC_GROW(ui.hits, ui.nhits + 1, alloc);
			k = &ui.hits[ui.nhits++];
			k->path = xstrdup(path);
			k->seq = seq;
			k->conflict = 0;
			k->op = d->op;
			k->old_no = d->old_no;
			k->new_no = d->new_no;
			k->text = xstrndup(d->text, d->len);
		}
	}
}

/*
 * Above this many changed files a search reads the files before it diffs
 * them, and diffs only those that can hold the pattern, unless there are
 * more of them than a command line takes.
 */
#define SEARCH_SCAN_MIN 500

#define SEARCH_SCAN_PATHS 2000

/*
 * Every line of every file's diff in section sec (unstaged, staged, or the
 * commit shown) that matches ui.search, from one git diff made when
 * searching. seq is the line's place among the diff lines of its file,
 * which is its R_LINE row in a diff pane.
 */
static void hits_build(enum sec sec)
{
	/* skipped files are left out, and a key or a huge diff stops it */
	struct diff_opts lo = ui.dopts;
	enum run_stop stop = RUN_DONE;
	struct argv only = ARGV_INIT;
	struct fdiff *fds = NULL;
	size_t n = 0, f;

	hits_clear();
	ui.hits_valid = true;
	ui.hits_sec = sec;
	/* the diffs the cache holds need no git at all */
	if (sec != SEC_COMMIT &&
	    dcache_each(sec == SEC_STAGED, file_hits, NULL))
		goto done;
	lo.exclude = ui.cfg.lim.skip;
	lo.nexclude = ui.cfg.lim.nskip;
	lo.lim.cancel_on_tty = true;
	lo.lim.max_lines =
		ui.cfg.lim.lines > 0 ? (size_t)ui.cfg.lim.lines * 10 : 0;
	lo.lim.stopped = &stop;
	/* this may take seconds, tell the user and how to stop it */
	set_msg(false, "searching all %s diffs... (any key stops it)",
		sec_name(sec));
	draw();
	/*
	 * In a big change set the files that can hold the pattern are found
	 * first, without their diffs, and only those are diffed.
	 */
	if (sec != SEC_COMMIT && ui.ntracked > SEARCH_SCAN_MIN) {
		if (diff_paths_matching(ui.r, sec == SEC_STAGED, ui.search, &lo,
					&only)) {
			msg_repo_err();
			goto out;
		}
		if (stop == RUN_DONE && !only.n)
			goto done;
		if (only.n <= SEARCH_SCAN_PATHS) {
			lo.only = only.v;
			lo.nonly = only.n;
		}
	}
	if (stop == RUN_DONE &&
	    (sec == SEC_COMMIT ?
		     load_commit_diff_all(ui.r,
					  ui.ccommit ? ui.ccommit : "HEAD", &lo,
					  &fds, &n) :
		     load_diff_all(ui.r, sec == SEC_STAGED, &lo, &fds, &n))) {
		msg_repo_err();
		goto out;
	}
	msg_clear();
	if (stop != RUN_DONE) {
		/* nothing to search, try again next time */
		ui.hits_valid = false;
		ui.stopped_by_key = stop != RUN_LIMIT;
		set_miss(stop == RUN_LIMIT ?
				 "not searched: the diffs are over %ld lines "
				 "(10 x carve.diffLimit)" :
				 "search stopped by a key",
			 ui.cfg.lim.lines * 10);
		goto out;
	}
	for (f = 0; f < n; f++)
		file_hits(&fds[f], NULL);
	fdiff_free_array(fds, n);
done:
	msg_clear();
	if (sec == SEC_UNSTAGED)
		conflict_hits();
	if (ui.nhits > 1)
		qsort(ui.hits, ui.nhits, sizeof(*ui.hits), hit_cmp);
out:
	argv_clear(&only);
}

/* Put the cursor on hit k, switching files as needed. */
static void hit_jump(size_t k)
{
	const struct hit *t = &ui.hits[k];
	size_t i, seq = 0;
	struct dpane *dp;

	if (!ui.path || strcmp(ui.path, t->path)) {
		for (i = 0; i < ui.nitems; i++)
			if (!ui.items[i].header &&
			    ui.items[i].sec == ui.hits_sec &&
			    !strcmp(item_path(i), t->path))
				break;
		if (i == ui.nitems) {
			set_miss("%s is not in the list", t->path);
			return;
		}
		ui.fcur = i;
		select_item();
		ui.dp[0].cur = ui.dp[0].top = ui.dp[1].cur = ui.dp[1].top = 0;
		ui.dp[0].ranging = ui.dp[1].ranging = false;
		diffs_stale();
		diffs_load();
	}
	ui.active = ui.hits_sec == SEC_STAGED ? P_STAGED : P_UNSTAGED;
	dp = active_dp();
	for (i = 0; i < dp->nrows; i++) {
		if (!row_searchable(&dp->rows[i]))
			continue;
		if (seq++ == t->seq) {
			dp->cur = i;
			return;
		}
	}
}

/*
 * Where the cursor is, as the searchable rows before it and whether it is
 * on one.
 */
static size_t cursor_seq(const struct dpane *dp, bool *on_line)
{
	size_t i, seq = 0;

	for (i = 0; i < dp->cur && i < dp->nrows; i++)
		if (row_searchable(&dp->rows[i]))
			seq++;
	*on_line = dp->cur < dp->nrows && row_searchable(&dp->rows[dp->cur]);
	return seq;
}

/*
 * The hit after (dir > 0) or before the cursor, wrapping around. -1 if
 * there is none.
 */
static long hit_next(const struct dpane *dp, int dir, bool *wrapped)
{
	const char *path = ui.path ? ui.path : "";
	bool on_line;
	size_t seq;
	size_t k;

	seq = cursor_seq(dp, &on_line);

	*wrapped = false;
	if (!ui.nhits)
		return -1;
	if (dir > 0) {
		for (k = 0; k < ui.nhits; k++) {
			int c = strcmp(ui.hits[k].path, path);

			if (c > 0 ||
			    (!c && (ui.hits[k].seq > seq ||
				    (!on_line && ui.hits[k].seq == seq))))
				return (long)k;
		}
		*wrapped = true;
		return 0;
	}
	for (k = ui.nhits; k > 0; k--) {
		int c = strcmp(ui.hits[k - 1].path, path);

		if (c < 0 || (!c && ui.hits[k - 1].seq < seq))
			return (long)k - 1;
	}
	*wrapped = true;
	return (long)ui.nhits - 1;
}

/*
 * The first hit in a file after the selected one (dir > 0), or the last in
 * a file before it, wrapping around. -1 if there are none.
 */
static long hit_other_file(int dir, bool *wrapped)
{
	const char *path = ui.path ? ui.path : "";
	size_t k;

	*wrapped = false;
	if (!ui.nhits)
		return -1;
	if (dir > 0) {
		for (k = 0; k < ui.nhits; k++)
			if (strcmp(ui.hits[k].path, path) > 0)
				return (long)k;
		*wrapped = true;
		return 0;
	}
	for (k = ui.nhits; k > 0; k--)
		if (strcmp(ui.hits[k - 1].path, path) < 0)
			return (long)k - 1;
	*wrapped = true;
	return (long)ui.nhits - 1;
}

/* Above this many changed files n searches the file shown first. */
#define SEARCH_FILE_FIRST 3000

/* The diff pane searches go through, and its hits up to date. */
static struct dpane *search_pane(void)
{
	struct dpane *dp = active_dp();
	enum sec sec;

	if (!dp)
		return NULL;
	sec = dp == &ui.dp[1] ? SEC_STAGED :
	      dp->commit      ? SEC_COMMIT :
				SEC_UNSTAGED;
	if (!ui.hits_valid || ui.hits_sec != sec)
		hits_build(sec);
	return dp;
}

void search_next(int dir)
{
	struct dpane *dp;
	size_t n, i, k;
	bool wrapped;
	long h;

	if (!ui.search || !*ui.search) {
		set_msg(false, "no search pattern (/)");
		return;
	}
	/*
	 * In a huge change set the file shown comes first, without the
	 * diff of every file, which takes seconds. That diff runs only
	 * when the search leaves the file.
	 */
	dp = active_dp();
	if (dp && ui.ntracked > SEARCH_FILE_FIRST && !ui.hits_valid) {
		for (i = dp->cur + (size_t)dir; i < dp->nrows;
		     i += (size_t)dir) {
			if (row_matches(dp, i, ui.search)) {
				dp->cur = i;
				set_msg(false, "a match in this file; "
					       "{search-next} searches the "
					       "other files too");
				return;
			}
		}
	}
	dp = search_pane();
	if (!dp) {
		/*
		 * the files listed, then those of the folded Untracked
		 * section
		 */
		for (;;) {
			n = ui.nitems;
			for (k = 1; k <= n; k++) {
				i = (ui.fcur + n + (size_t)dir * k) % n;
				if (!ui.items[i].header &&
				    smart_match(item_path(i),
						strlen(item_path(i)),
						ui.search)) {
					ui.fcur = i;
					select_item();
					dp_load(&ui.dp[0], ui.path, false);
					dp_load(&ui.dp[1], ui.path, true);
					return;
				}
			}
			if (ui.untracked_open || !untracked_match(ui.search))
				break;
			fold_untracked(1);
		}
		set_miss("not found: %s", ui.search);
		return;
	}
	/*
	 * The pane itself first, since it also shows what git diff does
	 * not (a new or renamed file, a conflict), then the other files.
	 */
	for (i = dp->cur + (size_t)dir; i < dp->nrows; i += (size_t)dir) {
		if (row_matches(dp, i, ui.search)) {
			dp->cur = i;
			set_msg(false, "%zu match%s in %s changes", ui.nhits,
				ui.nhits == 1 ? "" : "es",
				sec_name(ui.hits_sec));
			return;
		}
	}
	/* the search stopped before the other files, and hits_build said it */
	if (!ui.hits_valid)
		return;
	h = hit_other_file(dir, &wrapped);
	if (h < 0) {
		set_miss(NOT_FOUND_MSG, sec_name(ui.hits_sec), ui.search);
		return;
	}
	hit_jump((size_t)h);
	set_msg(false, "%s%zu match%s in %s changes",
		wrapped ? (dir > 0 ? "search wrapped to the top; " :
				     "search wrapped to the bottom; ") :
			  "",
		ui.nhits, ui.nhits == 1 ? "" : "es", sec_name(ui.hits_sec));
}

void act_search(void)
{
	char buf[256];

	if (!prompt("/", buf, sizeof(buf)))
		return;
	free(ui.search);
	ui.search = xstrdup(buf);
	ui.hits_valid = false;
	search_next(1);
}

static void filter_changed(const char *text)
{
	set_filter(text);
}

/*
 * / in the Files pane shows only the files whose path matches (smart
 * case), as it is typed. Enter keeps it (empty for none), and Esc puts
 * back the one before.
 */
void act_filter(void)
{
	char buf[256], *before = ui.filter ? xstrdup(ui.filter) : NULL;

	/* a new pattern, as a search, and Esc keeps the one before */
	buf[0] = '\0';
	if (!prompt_live("filter files: ", buf, sizeof(buf), filter_changed)) {
		set_filter(before);
		free(before);
		return;
	}
	free(before);
	set_filter(buf);
	if (!ui.filter)
		set_msg(false, "filter cleared");
	else
		set_msg(false, "%zu file%s match%s /%s ({clear} clears it)",
			filter_count(), filter_count() == 1 ? "" : "s",
			filter_count() == 1 ? "es" : "", ui.filter);
}

/* Ctrl-F lists every hit as "path:n12: text", to jump to. */
void act_search_list(void)
{
	char **lines, title[300];
	struct dpane *dp;
	long start, k;
	bool wrapped;
	size_t i;

	if (!ui.search || !*ui.search) {
		act_search();
		if (!ui.search || !*ui.search)
			return;
	}
	dp = search_pane();
	if (!dp) {
		ui.active = P_UNSTAGED;
		dp = search_pane();
	}
	if (!ui.nhits) {
		set_miss(NOT_FOUND_MSG, sec_name(ui.hits_sec), ui.search);
		return;
	}
	lines = xcalloc(ui.nhits, sizeof(*lines));
	for (i = 0; i < ui.nhits; i++) {
		const struct hit *t = &ui.hits[i];
		struct strbuf sb = STRBUF_INIT;

		if (t->conflict)
			sb_addf(&sb, "%s:c%zu: %s", t->path, t->conflict,
				t->text);
		else
			sb_addf(&sb, "%s:%c%d: %c%s", t->path,
				t->new_no ? 'n' : 'o',
				t->new_no ? t->new_no : t->old_no, t->op,
				t->text);
		lines[i] = sb_detach(&sb);
	}
	snprintf(title, sizeof(title),
		 "%zu match%s for \"%.200s\" in %s "
		 "changes",
		 ui.nhits, ui.nhits == 1 ? "" : "es", ui.search,
		 sec_name(ui.hits_sec));
	start = hit_next(dp, 1, &wrapped);
	k = pick_list(title, lines, ui.nhits, start < 0 ? 0 : (size_t)start,
		      paint_hit);
	for (i = 0; i < ui.nhits; i++)
		free(lines[i]);
	free(lines);
	if (k >= 0)
		hit_jump((size_t)k);
}
