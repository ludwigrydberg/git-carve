/* SPDX-License-Identifier: MIT */
#ifndef CARVE_UI_DVIEW_H
#define CARVE_UI_DVIEW_H

#include "ui/ui_int.h"

/*
 * Where the view of each file's diff was (dview.c), by the lines of the
 * file and not by rows, which change with every reload.
 */

/* The pane drops its diff. Where its view was is remembered. */
void dview_before(struct dpane *dp);
/*
 * The diff of path is loaded into the pane. It shows the lines it showed
 * the last time, at the same height, and else its first rows.
 */
void dview_after(struct dpane *dp, const char *path, bool cached);
/*
 * Another file is selected. The view of each pane is remembered and the
 * panes start from their first row until the diffs are loaded.
 */
void dview_leave(void);
/*
 * After more context or whole functions the cursor's hunk is all on the
 * screen where it fits, else the cursor is in the middle.
 */
void dview_show_hunk(struct dpane *dp);

/*
 * The rows above the pane's diff rows: the end of the file before with
 * all files, the row of the file before one file at a time.
 */
int dview_above(const struct dpane *dp);
/*
 * The pane's top counted with the row of the file before one file at a
 * time, which scrolls like a row of the diff, and setting it so.
 */
size_t dview_vtop(const struct dpane *dp);
void dview_set_vtop(struct dpane *dp, size_t vtop);

/* The rows of a pane before an undo, to find what it changed. */
struct dview_mark {
	struct dpane *dp;
	char *shown;
	char **text;
	size_t n;
};
void dview_mark(struct dpane *dp, struct dview_mark *m);
/* The cursor on the first line that differs from the mark, if one does. */
void dview_to_change(struct dview_mark *m);
void dview_mark_free(struct dview_mark *m);
void dview_free(void);

#endif
