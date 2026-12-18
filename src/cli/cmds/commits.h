/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CMDS_COMMITS_H
#define CARVE_CMDS_COMMITS_H

#include "cli/cmds/cmd.h"

/* Commands that make, split and show commits. */

cmd_fn cmd_prefix;
/*
 * The commit message being written (the TUI's message pane): printed,
 * set from a file (- for stdin), cleared, or the text it starts from.
 */
cmd_fn cmd_message;
cmd_fn cmd_commit;
cmd_fn cmd_split;
cmd_fn cmd_place;
cmd_fn cmd_show;

#endif
