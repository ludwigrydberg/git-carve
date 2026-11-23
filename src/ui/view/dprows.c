// SPDX-License-Identifier: MIT
/* The rows of a diff pane, emptied and added to. */
#include "ui/view/dprows.h"
#include "ui/ui_int.h"
#include "read/diff.h"

#include <stdlib.h>

void dp_clear(struct dpane *dp)
{
	size_t i;

	fdiff_free(dp->fd);
	free(dp->fd);
	dp->fd = NULL;
	dp->nrows = 0;
	dp->nmarked = 0;
	for (i = 0; i < dp->nctext; i++)
		free(dp->ctext[i]);
	free(dp->ctext);
	dp->ctext = NULL;
	dp->nctext = 0;
}

void dp_push(struct dpane *dp, enum row_kind k, size_t h, size_t j,
	     const char *note)
{
	ALLOC_GROW(dp->rows, dp->nrows + 1, dp->arows);
	dp->rows[dp->nrows++] = (struct row){ k, h, j, note, false };
}

void dp_push_note(struct dpane *dp, const char *note)
{
	dp_push(dp, R_NOTE, 0, 0, note);
}
