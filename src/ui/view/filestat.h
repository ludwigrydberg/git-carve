/* SPDX-License-Identifier: MIT */
#ifndef CARVE_FILESTAT_H
#define CARVE_FILESTAT_H

#include "ui/ui_int.h"

/* The loaded status of the files. */

/* ui.tracked holds for the index file as it is now (or cannot tell). */
bool status_still(void);
/* The index file was written by us without changing what status said. */
void status_restamp(void);
/* The status entry of the selected path (either section), or NULL. */
struct file_status *cur_fs(void);

#endif
