/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ACTIONS_ACT_TRAILER_H
#define CARVE_ACTIONS_ACT_TRAILER_H

#include <stdbool.h>

/*
 * T (gT anywhere): the trailer menu for what the Message pane shows, the
 * message being written or a commit, or in the Series pane the marked
 * commits.
 */
void act_trailers(void);
/*
 * Whether T takes their side: on a conflicted file outside the Series
 * pane. Elsewhere it opens the trailer menu.
 */
bool t_takes_side(void);
/* T: their side of a conflict, elsewhere the trailer menu. */
void act_theirs_or_trailers(void);

#endif
