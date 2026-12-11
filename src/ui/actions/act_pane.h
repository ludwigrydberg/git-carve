/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ACT_PANE_H
#define CARVE_ACT_PANE_H

#include "ui/ui_int.h"

/*
 * The keys of the panes (1 to 4 and `), for the action being run
 * (ui.cur_act): go to the pane it names, shown again when it was hidden,
 * or back to the pane before.
 */
void act_focus_key(void);
/*
 * A key in the message pane. The movement keys scroll it and e writes the
 * message. True when it was one of those, or one that does nothing here,
 * which is then said. The keys that work anywhere go on.
 */
bool message_pane_key(enum action act);
/* After an action, the pane that was active before it, for ` to go back. */
void focus_moved(int before);
/* Ctrl-W: resize the panes. */
void act_resize(void);
/* o: the active pane alone on the screen, or back. */
void act_zoom(void);
/* gl: tabs and trailing spaces shown in the diffs and in D, or not. */
void act_show_ws(void);

#endif
