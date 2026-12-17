/* SPDX-License-Identifier: MIT */
#ifndef CARVE_PREFIX_H
#define CARVE_PREFIX_H

#include "ui/ui_int.h"

/*
 * The second key after the prefix key first (g), with a menu of what
 * follows it in the pane in focus shown meanwhile, or the one-line hint
 * where the menu does not fit.
 */
int prefix_key(int first);

#endif
