/* SPDX-License-Identifier: MIT */
#ifndef CARVE_UI_STATE_H
#define CARVE_UI_STATE_H

#include "ui/ui_int.h"

void load_head(void);
/*
 * "%h %s" of rev with the subject quoted, without git while the title
 * knows the abbreviation. NULL if rev is no commit.
 */
char *commit_line(const char *rev, bool quote);
/* ui.tracked holds for the index file as it is now (or cannot tell). */
bool status_still(void);
/* The index file was written by us without changing what status said. */
void status_restamp(void);
/* undo_flush, which writes only the index's tree cache */
int flush_undo(void);
/* Anything staged (no git while the status read holds). */
bool staged_any(void);
/* Status, HEAD, the operation in progress and the diffs, read again. */
void reload(void);
/* reload, also reading again what no command of ours changes (F5) */
void reload_full(void);
/*
 * After a command that changed only the index entry of path (a line or
 * file staged): read that path's status and diffs again, not everything.
 */
void reload_path(const char *path);
void sv_show(void);
int tracked_clean_now(void);

/* The commit message being written, from its file (no git). */
void load_draft(void);
/* What the message pane shows, the message of the commit shown or the draft. */
const struct strbuf *pane_message(void);
/* The status entry of the selected path (either section), or NULL. */
struct file_status *cur_fs(void);
void read_view_config(void);

#endif
