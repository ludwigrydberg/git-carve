/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CMDS_CMD_H
#define CARVE_CMDS_CMD_H

#include "base/git.h"

/*
 * A command of git-carve-cli: its arguments after the command's name.
 * Returns 0, or -1 with a message in r->err.
 */
typedef int cmd_fn(struct repo *r, int argc, char **argv);

#endif
