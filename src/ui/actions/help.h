/* SPDX-License-Identifier: MIT */
#ifndef CARVE_HELP_H
#define CARVE_HELP_H

#include "ui/ui_int.h"

/* The help overlay. */
enum action help_pick(void);
/*
 * The one line help has for action a where the help of the pane in focus
 * lists it or it works in every pane (zz, kept out of the short help),
 * else NULL.
 */
const char *help_brief_here(enum action a);
/* "Keys in the Series pane", for the pane in focus. */
const char *help_pane_name(void);

#endif
