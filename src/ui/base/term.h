/* SPDX-License-Identifier: MIT */
#ifndef CARVE_UI_TERM_H
#define CARVE_UI_TERM_H

#include "ui/ui_int.h"

/* The most lines of the screen's bottom a question takes. */
#define QUESTION_LINES 3

/*
 * A question at the bottom line, for a decision after an operation
 * stopped (the questions before one are in actions/confirm.h). Only y
 * says yes.
 */
bool ask_line(const char *question);
void show_warnings(void);
/* Ctrl-Z handled by us (leaving curses first), or by the default. */
void set_tstp(bool ours);
/*
 * Until a key can be read, ms pass (-1 for ever) or a Ctrl-Z came, also
 * one that came just before.
 */
void wait_key(int ms);
/* Leave curses for a child that needs the terminal, and come back. */
void suspend_curses(void);
void resume_curses(void);

#endif
