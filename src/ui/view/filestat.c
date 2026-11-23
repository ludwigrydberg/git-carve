// SPDX-License-Identifier: MIT
/*
 * The status of the files as it was loaded: the current file's, and whether
 * it still holds for the index file now.
 */
#include "ui/view/filestat.h"
#include "base/git.h"

#include <stdlib.h>
#include <string.h>

bool status_still(void)
{
	char *now;
	bool ok;

	if (!ui.status_stamp)
		return true;
	now = repo_index_stamp(ui.r);
	ok = now && !strcmp(now, ui.status_stamp);
	free(now);
	return ok;
}

void status_restamp(void)
{
	free(ui.status_stamp);
	ui.status_stamp = repo_index_stamp(ui.r);
}

struct file_status *cur_fs(void)
{
	size_t i;

	if (ui.path_commit)
		return NULL; /* a file of the commit shown */
	for (i = 0; ui.path && i < ui.nfs; i++)
		if (!strcmp(ui.fs[i].path, ui.path))
			return &ui.fs[i];
	return NULL;
}
