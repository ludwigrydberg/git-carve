/* SPDX-License-Identifier: MIT */
#ifndef CARVE_DPROWS_H
#define CARVE_DPROWS_H

#include "ui/ui_int.h"

/* The rows of a diff pane. */

void dp_clear(struct dpane *dp);
void dp_push(struct dpane *dp, enum row_kind k, size_t h, size_t j,
	     const char *note);
/* A row with a note, such as why there is no diff. */
void dp_push_note(struct dpane *dp, const char *note);

#endif
