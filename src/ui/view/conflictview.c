// SPDX-License-Identifier: MIT
/* A conflicted file in the diff pane, its rows from the core. */
#include "ui/view/conflictview.h"
#include "ui/ui_int.h"
#include "ui/view/dprows.h"

#include <stdlib.h>

const char *ctext_add(struct dpane *dp, char *s)
{
	dp->ctext = xrealloc(dp->ctext, (dp->nctext + 1) * sizeof(char *));
	dp->ctext[dp->nctext++] = s;
	return s;
}

void conflict_rows(struct dpane *dp, const char *path)
{
	struct crow *v;
	size_t n;
	size_t i;

	n = conflict_view(&ui.cnums, path, &v);

	/* the pane keeps the texts (ctext), and the array goes */
	for (i = 0; i < n; i++) {
		if (v[i].style == CROW_NOTE) {
			/* the keys as bound, since notes are drawn as they are */
			struct strbuf t = STRBUF_INIT;

			keys_subst(&ui.keys, v[i].text, &t, false);
			free(v[i].text);
			v[i].text = sb_detach(&t);
		}
		dp_push(dp, R_NOTE, v[i].num, (size_t)v[i].style,
			ctext_add(dp, v[i].text));
	}
	free(v);
}
