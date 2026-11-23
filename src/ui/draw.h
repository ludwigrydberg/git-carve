/* SPDX-License-Identifier: MIT */
#ifndef CARVE_UI_DRAW_H
#define CARVE_UI_DRAW_H

#include "ui/ui_int.h"

/* The whole screen, or what fits a terminal too small for it. */
void draw(void);
/*
 * The screen behind an overlay. It is drawn but not sent to the terminal
 * until the overlay is on it too, or holding a key would show it without
 * one.
 */
void draw_under(void);

#endif
