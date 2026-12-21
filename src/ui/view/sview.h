/* SPDX-License-Identifier: MIT */
#ifndef CARVE_UI_SVIEW_H
#define CARVE_UI_SVIEW_H

#include "base/git.h"
#include "ui/ui_int.h"

/* sview.c, the Series pane */

/*
 * The series of HEAD down to the base of range (<base>.. ), or else to
 * HEAD's upstream or what the remotes have. Only its first rows load.
 */
int sv_open(struct repo *r, const char *range);
void sv_release(void);
/* The rows, the work tree's row first. */
size_t sv_rows(void);
/* The commit of row, NULL for the work tree. */
const char *sv_commit(size_t row);
size_t sv_row_of(const char *id);
/* With the cursor on the last row loaded, load more of the history. */
void sv_grow(size_t row);
void sv_load_range(void);
void sv_label(size_t k, char *buf, size_t len);
/*
 * The row of ids shown at row p of the series while a commit is placed:
 * the commit moved taken out and put in at ui.place.at.
 */
size_t sv_place_index(size_t p);
/*
 * What ! marks on row k of the commits, as TR_*: for a commit of the range
 * that is no merge, a missing Signed-off-by where the series signs off.
 */
unsigned sv_trailers(size_t k);
/* The commits marked (m) for squash-into, by id, so a reload keeps them. */
bool smark_has(const char *id);
void smark_toggle(const char *id);
void smarks_clear(void);
/* Whether the commit shown is HEAD. */
bool head_shown(void);
/*
 * Open the series again when HEAD moved (or full, also when the upstream
 * changed). A step forward only adds rows.
 */
void sv_refresh(bool full);
/*
 * At the start the cursor goes on the work tree if it has tracked changes
 * (dirty), else on HEAD. After that a refresh keeps the row.
 */
void sv_follow(bool dirty);
/* Whether the Series pane is there (a repository with commits). */
bool series_mode(void);

#endif
