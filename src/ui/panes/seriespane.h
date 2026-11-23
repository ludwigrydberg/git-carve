/* SPDX-License-Identifier: MIT */
#ifndef CARVE_PANES_SERIESPANE_H
#define CARVE_PANES_SERIESPANE_H

#include "ui/ui_int.h"

/* Drawing the Series pane. */

size_t series_len(void);
/* The widest row of the Series pane, in columns. */
int series_width(void);
void draw_series(void);
/* Whether the Series pane is there (a repository with commits). */
bool series_mode(void);

#endif
