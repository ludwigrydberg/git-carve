/* SPDX-License-Identifier: MIT */
#ifndef CARVE_DPLOAD_H
#define CARVE_DPLOAD_H

#include "ui/ui_int.h"

/* Loading the diff panes. */

void dp_push(struct dpane *dp, enum row_kind k, size_t h, size_t j,
	     const char *note);
/* Show a placeholder until the diffs of the selected file are loaded. */
void diffs_stale(void);
void dp_clear(struct dpane *dp);
/* The unstaged (or cached) diff of path into the pane, up to the limit. */
void dp_load(struct dpane *dp, const char *path, bool cached);
/*
 * A file's diff for the view of all files, from the diff cache only, and
 * no git. False when the cache does not have it.
 */
bool dp_preview(struct dpane *dp, const char *path, bool cached);
/* A row with a note, such as why there is no diff. */
void dp_push_note(struct dpane *dp, const char *note);
const char *commit_from(const char *path);
/* Load the diffs of the selected file, if they are stale. */
void diffs_load(void);

#endif
