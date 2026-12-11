/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CMDS_HISTORY_H
#define CARVE_CMDS_HISTORY_H

#include "base/git.h"

/* Commands on the commits of the series. */

int cmd_move(struct repo *r, int argc, char **argv);
int cmd_drop(struct repo *r, int argc, char **argv);
int cmd_reword(struct repo *r, int argc, char **argv);
int cmd_edit(struct repo *r, int argc, char **argv);
int cmd_absorb(struct repo *r, int argc, char **argv);
/*
 * The commits that last touched the lines of a change (the f and t
 * pickers' b): "<lines>/<blamed> <short id> <subject>", most first.
 */
int cmd_blame(struct repo *r, int argc, char **argv);
int cmd_fixup(struct repo *r, int argc, char **argv);
int cmd_squash(struct repo *r, int argc, char **argv);
int cmd_signoff(struct repo *r, int argc, char **argv);
int cmd_trailer(struct repo *r, int argc, char **argv);
int cmd_trailer_people(struct repo *r, int argc, char **argv);
int cmd_trailer_tidy(struct repo *r, int argc, char **argv);
int cmd_squash_into(struct repo *r, int argc, char **argv);
int cmd_fixup_to(struct repo *r, int argc, char **argv);
int cmd_defer(struct repo *r, int argc, char **argv);
int cmd_continue(struct repo *r, int argc, char **argv);
int cmd_abort(struct repo *r, int argc, char **argv);

#endif
