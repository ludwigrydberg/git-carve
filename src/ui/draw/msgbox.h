/* SPDX-License-Identifier: MIT */
#ifndef CARVE_MSGBOX_H
#define CARVE_MSGBOX_H

#include "ui/ui_int.h"

/* The message box. */

/* Lines of text wrapped to a width, each allocated. */
struct wrapped {
	char **v;
	size_t n, alloc;
};

/*
 * s in lines of cols columns, a line for each of its own, broken at spaces
 * and else where it has to be.
 */
void wrap_text(struct wrapped *w, const char *s, int cols);
void wrapped_free(struct wrapped *w);

void draw_msg_box(void);
bool msg_box_key(int c);

#endif
