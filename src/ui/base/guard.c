// SPDX-License-Identifier: MIT
/* The repository a question asks about, as the screen showed it. */
#include "ui/base/guard.h"
#include <stdlib.h>
#include <string.h>
#include "base/carvelock.h"
#include "base/catfile.h"
#include "base/git.h"
#include "base/util.h"
#include "ui/base/msg.h"
#include "ui/ui_int.h"

/* Whether a and b say the same, NULL meaning none. */
static bool same_or_none(const char *a, const char *b)
{
	return a && b ? !strcmp(a, b) : a == b;
}

static void guard_release(void)
{
	free(ui.guard.oid);
	free(ui.guard.branch);
	free(ui.guard.stamp);
	memset(&ui.guard, 0, sizeof(ui.guard));
}

void guard_arm(void)
{
	guard_release();
	ui.guard.armed = true;
	ui.guard.oid = ui.head_oid ? xstrdup(ui.head_oid) : NULL;
	/* read as at the yes, from the files, without git */
	ui.guard.branch = repo_head_branch(ui.r, &ui.guard.branch_known);
	ui.guard.stamp = repo_index_stamp(ui.r);
}

/* What changed since guard_arm, or NULL. */
static const char *changed(void)
{
	char *now = repo_rev(ui.r, "HEAD");
	const char *why = NULL;
	bool known;

	if (!same_or_none(now, ui.guard.oid))
		why = STALE_HEAD_MSG;
	free(now);
	if (why)
		return why;
	now = repo_head_branch(ui.r, &known);
	if (known && ui.guard.branch_known &&
	    !same_or_none(now, ui.guard.branch))
		why = BRANCH_CHANGED_MSG;
	free(now);
	if (why || !ui.guard.stamp)
		return why;
	now = repo_index_stamp(ui.r);
	if (!same_or_none(now, ui.guard.stamp))
		why = INDEX_CHANGED_Q_MSG;
	free(now);
	return why;
}

bool guard_yes(bool yes)
{
	const char *why;

	if (!yes) {
		ui.declined = true;
		return false;
	}
	if (!ui.guard.armed)
		return true;
	ui.guard.armed = false;
	why = changed();
	if (!why)
		return true;
	set_msg(true, "%s", why);
	ui.guard.refused = true;
	ui.declined = true;
	return false;
}
