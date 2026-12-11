/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CMDS_COMMITS_H
#define CARVE_CMDS_COMMITS_H

#include "base/git.h"

/* Commands that make, split and show commits. */

int cmd_prefix(struct repo *r, int argc, char **argv);
/*
 * The commit message being written (the TUI's message pane): printed,
 * set from a file (- for stdin), cleared, or the text it starts from.
 */
int cmd_message(struct repo *r, int argc, char **argv);
int cmd_commit(struct repo *r, int argc, char **argv);
int cmd_split(struct repo *r, int argc, char **argv);
int cmd_place(struct repo *r, int argc, char **argv);
int cmd_show(struct repo *r, int argc, char **argv);

#endif
