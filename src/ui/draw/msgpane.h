/* SPDX-License-Identifier: MIT */
#ifndef CARVE_PANES_MSGPANE_H
#define CARVE_PANES_MSGPANE_H

#include "ui/ui_int.h"

/* Drawing the Message pane. */

/*
 * The message pane. It shows the commit message being written as it is,
 * with comment lines dim, or what e and c do without one.
 */
void draw_message(void);

#endif
