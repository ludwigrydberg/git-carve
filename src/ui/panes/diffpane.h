/* SPDX-License-Identifier: MIT */
#ifndef CARVE_PANES_DIFFPANE_H
#define CARVE_PANES_DIFFPANE_H

#include "ui/ui_int.h"

/* Drawing the diff panes. */

bool in_frange(size_t k);
void draw_diff(struct dpane *dp, bool active);
bool cursor_has_pair(void);

#endif
