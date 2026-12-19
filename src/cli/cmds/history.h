/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CMDS_HISTORY_H
#define CARVE_CMDS_HISTORY_H

#include "cli/cmds/cmd.h"

/* Commands on the commits of the series. */

cmd_fn cmd_move;
cmd_fn cmd_drop;
cmd_fn cmd_reword;
cmd_fn cmd_edit;
cmd_fn cmd_absorb;
/*
 * The commits that last touched the lines of a change (the f and t
 * pickers' b): "<lines>/<blamed> <short id> <subject>", most first.
 */
cmd_fn cmd_blame;
cmd_fn cmd_fixup;
cmd_fn cmd_squash;
cmd_fn cmd_squash_into;
cmd_fn cmd_drop_commit;
cmd_fn cmd_move_commit;
cmd_fn cmd_fixup_to;
cmd_fn cmd_defer;
cmd_fn cmd_continue;
cmd_fn cmd_abort;

#endif
