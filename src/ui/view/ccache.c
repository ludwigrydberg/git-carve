// SPDX-License-Identifier: MIT
/*
 * The diffs of the commit shown. A commit does not change, so one git diff
 * of all its files serves every file of it while the view (-U, -W, -w) is
 * the same: the first file costs the git it would cost alone, and moving
 * on to the next file in the view of all files none.
 */
#include "ui/view/ccache.h"
#include "shared/cdiff.h"

#include <stdlib.h>
#include <string.h>

/* With more files than this the commit's files load one at a time. */
#define CCACHE_MAX_FILES 3000

static struct {
	char *commit; /* the commit the diffs are of, NULL for none */
	int context;
	bool function_context, ignore_ws;
	struct fdiff *f; /* sorted by path */
	size_t n;
	bool none; /* over the limits: no diffs */
} cc;

static const char *fd_path(const struct fdiff *fd)
{
	return fd->new_path ? fd->new_path : fd->old_path;
}

static int fd_cmp(const void *a, const void *b)
{
	const char *pa = fd_path(a), *pb = fd_path(b);

	return strcmp(pa ? pa : "", pb ? pb : "");
}

void ccache_drop(void)
{
	fdiff_free_array(cc.f, cc.n);
	free(cc.commit);
	memset(&cc, 0, sizeof(cc));
}

static bool same_view(void)
{
	return cc.commit && ui.ccommit && !strcmp(cc.commit, ui.ccommit) &&
	       cc.context == ui.dopts.context &&
	       cc.function_context == ui.dopts.function_context &&
	       cc.ignore_ws == ui.dopts.ignore_ws;
}

/*
 * The diffs of the commit shown, loaded once with the limits of from.
 * False over the limits or when a key stopped the load, which is tried
 * again the next time.
 */
static bool fill(const struct diff_opts *from)
{
	enum run_stop stop = RUN_DONE;
	struct diff_opts lo = *from;

	if (!ui.ccommit)
		return false;
	if (same_view())
		return !cc.none;
	ccache_drop();
	cc.commit = xstrdup(ui.ccommit);
	cc.context = ui.dopts.context;
	cc.function_context = ui.dopts.function_context;
	cc.ignore_ws = ui.dopts.ignore_ws;
	cc.none = true;
	if (ui.ncfiles > CCACHE_MAX_FILES)
		return false;
	/* skipped files are left out, and a huge commit loads by file */
	lo.exclude = ui.cfg.lim.skip;
	lo.nexclude = ui.cfg.lim.nskip;
	lo.lim.max_lines =
		ui.cfg.lim.lines > 0 ? (size_t)ui.cfg.lim.lines * 10 : 0;
	lo.lim.stopped = &stop;
	if (load_commit_diff_all(ui.r, cc.commit, &lo, &cc.f, &cc.n) ||
	    stop != RUN_DONE) {
		/* the file's own load says what went wrong */
		sb_reset(&ui.r->err);
		fdiff_free_array(cc.f, cc.n);
		cc.f = NULL;
		cc.n = 0;
		if (stop == RUN_CANCELLED) {
			*from->lim.stopped = stop;
			ccache_drop();
		}
		return false;
	}
	qsort(cc.f, cc.n, sizeof(*cc.f), fd_cmp);
	cc.none = false;
	return true;
}

/* Lines of fd's diff, which carve.diffLimit holds a file's load to. */
static size_t fd_lines(const struct fdiff *fd)
{
	size_t h, n = 0;

	for (h = 0; h < fd->nhunks; h++)
		n += fd->hunks[h].nlines;
	return n;
}

bool ccache_get(const char *path, const struct diff_opts *lo,
		struct fdiff **out)
{
	struct fdiff key = { 0 }, *fd;

	if (!path || (lo ? !fill(lo) : !same_view() || cc.none))
		return false;
	key.new_path = (char *)path;
	fd = bsearch(&key, cc.f, cc.n, sizeof(*cc.f), fd_cmp);
	/* over the limit of one file it loads by itself, and says so */
	if (!fd ||
	    (ui.cfg.lim.lines > 0 && fd_lines(fd) > (size_t)ui.cfg.lim.lines))
		return false;
	*out = xmalloc(sizeof(**out));
	fdiff_dup(fd, *out);
	return true;
}
