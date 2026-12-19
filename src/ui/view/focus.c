// SPDX-License-Identifier: MIT
/* Which pane is active, its diff side, and the order Tab goes through. */
#include "ui/view/focus.h"
#include "ui/ui_int.h"
#include "ui/view/sview.h"

int one_side(void)
{
	if (ui.active == P_STAGED)
		return 1;
	if (ui.active == P_UNSTAGED)
		return 0;
	/*
	 * the cursor's section decides, and a Staged file shows its staged
	 * diff
	 */
	return ui.fcur < ui.nitems && ui.items[ui.fcur].sec == SEC_STAGED;
}

struct dpane *active_dp(void)
{
	if (ui.active == P_UNSTAGED)
		return &ui.dp[0];
	if (ui.active == P_STAGED)
		return &ui.dp[1];
	return NULL;
}

/*
 * The panes Tab goes through, in the order Series, the message, the diffs
 * and Files, as the Vim plugin goes. Layout one has one diff pane, the
 * one of the cursor's section. Returns how many there are.
 */
static int pane_order(int order[NPANES])
{
	int n = 0;

	if (series_mode() && !ui.series_hidden)
		order[n++] = P_SERIES;
	if (ui.lay.msg_on && ui.lay.msg_box)
		order[n++] = P_MESSAGE;
	if (ui.lay.one) {
		order[n++] = one_side() ? P_STAGED : P_UNSTAGED;
	} else {
		order[n++] = P_UNSTAGED;
		order[n++] = P_STAGED;
	}
	order[n++] = P_FILES;
	return n;
}

bool pane_shown(int pane)
{
	int order[NPANES], n = pane_order(order), i;

	for (i = 0; i < n; i++)
		if (order[i] == pane)
			return true;
	return false;
}

int pane_after(int pane, int dir)
{
	int order[NPANES], n = pane_order(order), i;

	for (i = 0; i < n && order[i] != pane; i++)
		;
	if (i == n)
		i = 0;
	return order[(i + dir + n) % n];
}
