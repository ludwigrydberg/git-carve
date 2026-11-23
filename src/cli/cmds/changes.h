/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CMDS_CHANGES_H
#define CARVE_CMDS_CHANGES_H

#include "base/git.h"

/* Commands on lines and files. */

int cmd_diff(struct repo *r, int argc, char **argv);
int cmd_stage(struct repo *r, int argc, char **argv);
int cmd_unstage(struct repo *r, int argc, char **argv);
int cmd_stage_file(struct repo *r, int argc, char **argv);
int cmd_unstage_file(struct repo *r, int argc, char **argv);
int cmd_substitute(struct repo *r, int argc, char **argv);
int cmd_discard(struct repo *r, int argc, char **argv);
int cmd_remove(struct repo *r, int argc, char **argv);
int cmd_ignore(struct repo *r, int argc, char **argv);
int cmd_discard_file(struct repo *r, int argc, char **argv);
int cmd_resolve(struct repo *r, int argc, char **argv);
int cmd_renames(struct repo *r, int argc, char **argv);
int cmd_stage_move(struct repo *r, int argc, char **argv);
int cmd_unstage_move(struct repo *r, int argc, char **argv);
int cmd_set_staged(struct repo *r, int argc, char **argv);

#endif
