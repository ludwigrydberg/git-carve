/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CMDS_CHANGES_H
#define CARVE_CMDS_CHANGES_H

#include "cli/cmds/cmd.h"

/* Commands on lines and files. */

cmd_fn cmd_diff;
cmd_fn cmd_stage;
cmd_fn cmd_unstage;
cmd_fn cmd_stage_file;
cmd_fn cmd_unstage_file;
cmd_fn cmd_substitute;
cmd_fn cmd_discard;
cmd_fn cmd_remove;
cmd_fn cmd_ignore;
cmd_fn cmd_discard_file;
cmd_fn cmd_resolve;
cmd_fn cmd_renames;
cmd_fn cmd_stage_move;
cmd_fn cmd_unstage_move;
cmd_fn cmd_set_staged;

#endif
