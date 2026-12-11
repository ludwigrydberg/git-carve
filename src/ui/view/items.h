/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ITEMS_H
#define CARVE_ITEMS_H

#include "ui/ui_int.h"

/* The rows of the Files pane. */

/* The section of the selected file. */
enum sec path_sec(void);
/*
 * The Files list in git status's order. The commit shown, Staged, Unstaged
 * (tracked files, and the new files of a commit being split), and
 * Untracked, folded at first.
 */
void build_items(void);
/*
 * Whether item k is a section's row (Staged, Unstaged, Untracked): Enter
 * or Space there takes all its files. Not the Commit section's.
 */
bool item_is_section(size_t k);
/* The row of the section sec, or of the Untracked one with untracked, or -1. */
size_t section_row(enum sec sec, bool untracked);
/*
 * Item off rows below the section's row at row, kept within the section
 * (its last file when it got shorter).
 */
size_t stay_place(size_t row, size_t off);
/*
 * Put the Files cursor on a file, past the section and directory rows it
 * is on, or back to the last file when there is none below. With no file
 * at all it goes on a section row, the folded Untracked one.
 */
void fcur_on_file(void);
const char *sec_name(enum sec s);
/* The path of item k of the Files list, a file of the commit shown too. */
const char *item_path(size_t k);
/*
 * The place of the selected file among the files of section sec, from 1,
 * and how many there are. False when it is not in that section.
 */
bool file_place(enum sec sec, size_t *at, size_t *of);
bool item_is_dir(size_t k);
bool item_is_fold(size_t k);
bool item_stop(size_t k);
size_t section_files(enum sec sec, bool untracked, size_t **out);
void fold_untracked(int how);
bool untracked_match(const char *pattern);
bool untracked_shown(void);
void set_filter(const char *pattern);
size_t filter_count(void);
/* The file under the Files cursor becomes the one the diff panes show. */
void select_item(void);

#endif
