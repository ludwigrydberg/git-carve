/* SPDX-License-Identifier: MIT */
#ifndef CARVE_MSG_H
#define CARVE_MSG_H

#include "ui/ui_int.h"

/* Messages in the status line. */

/* with err, an operation refused or failed, shown in a box (msg_box) */
/* A search or a jump that found nothing, on the bottom line as an error. */
void set_miss(const char *fmt, ...);
/* A warning, in a box like a refusal's, titled "Warning". */
void set_warn(const char *fmt, ...);
void msg_clear(void);
void msg_repo_err(void);
/* ui.c, messages (a refusal in a box with set_msg(true)) and the active pane */
void set_msg(bool err, const char *fmt, ...) PRINTF_LIKE(2, 3);
/*
 * After the result of an action that left an undo entry, the key that
 * takes it back. Not while an operation is in progress, where undo
 * waits for its end or its abort.
 */
void msg_undo_hint(void);

#endif
