/* SPDX-License-Identifier: MIT */
#ifndef CARVE_UI_TERM_H
#define CARVE_UI_TERM_H

#include "ui/ui_int.h"

/* The most lines of the screen's bottom a question takes. */
#define QUESTION_LINES 3

/* A question at the bottom line. Only y says yes. */
bool confirm(const char *question);
/*
 * A question with two answers that both act: 1 for y, 0 for n or Enter,
 * -1 for any other key (Esc), which gives up.
 */
int confirm_or_cancel(const char *question);
/* confirm with a question of ops/ask.h, which it releases. */
bool ask_yes(struct strbuf *q);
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
