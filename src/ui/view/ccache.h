/* SPDX-License-Identifier: MIT */
#ifndef CARVE_UI_CCACHE_H
#define CARVE_UI_CCACHE_H

#include "ui/ui_int.h"

/*
 * The diff of path in the commit shown (ui.ccommit), from one git diff of
 * the whole commit made the first time one of its files is asked for.
 * False when the commit or the file is over the limits, and then it loads
 * by itself. *out is a copy. With lo the git that loads the commit is
 * stopped by a key as a file's load is, and then *lo->lim.stopped says so.
 * A preview passes NULL and only takes what is loaded.
 */
bool ccache_get(const char *path, const struct diff_opts *lo,
		struct fdiff **out);
void ccache_drop(void);

#endif
