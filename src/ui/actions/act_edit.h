/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ACTIONS_ACT_EDIT_H
#define CARVE_ACTIONS_ACT_EDIT_H

#include "ui/ui_int.h"

/* Keys that change the work tree. */

/*
 * text (len bytes) in $EDITOR, in a temporary file named name, whose
 * extension tells the editor the syntax. *out gets what was saved. Returns
 * -1 with the message line set when that could not be done.
 */
int edit_text(const char *name, const char *text, size_t len,
	      struct strbuf *out);
/* The base name of path, which the editor's file is named after. */
const char *base_name(const char *path);
/*
 * :s/pattern/replacement/[gi] on the selected lines (marked, the range,
 * the line or the hunk under the cursor), and :%s/.../ on the whole file.
 * The work tree changes, as with E, and u undoes it.
 */
void act_substitute(const char *expr);
/*
 * The new-side line of dp's cursor, the next one for a removed line, or 0
 * without a diff.
 */
int dp_cursor_line(const struct dpane *dp);
void act_open_file(void);
/* O: our side of a conflict. */
void act_take_ours(void);
void act_discard(void);
void act_resolve(bool theirs);
void act_remove(void);
void act_ignore(void);

#endif
