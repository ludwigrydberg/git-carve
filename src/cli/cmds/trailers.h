/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CMDS_TRAILERS_H
#define CARVE_CMDS_TRAILERS_H

#include "cli/cmds/cmd.h"

/* Commands on trailers, of commits of the series or of the draft. */

cmd_fn cmd_signoff;
cmd_fn cmd_trailer;
cmd_fn cmd_trailer_people;
cmd_fn cmd_trailer_tidy;

#endif
