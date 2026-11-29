/* SPDX-License-Identifier: MIT */
#ifndef CARVE_OPS_HELP_H
#define CARVE_OPS_HELP_H
/*
 * The help of every action, for every frontend: the sections it is listed
 * in, the panes whose help lists it and what it does, in one line and at
 * length. The TUI builds its help from it, and git-carve-serve gives it
 * to the editor. Keys are named as {undo}, for the frontend to put its
 * own keys in, and each frontend has its own keys and actions.
 */
#include <stddef.h>

/* Where the help of a pane lists an action. */
enum {
	HELP_FILES = 1 << 0,
	HELP_DIFF = 1 << 1,
	HELP_SERIES = 1 << 2,
	HELP_MSG = 1 << 3,
	HELP_ANY = HELP_FILES | HELP_DIFF | HELP_SERIES | HELP_MSG,
	HELP_OP = 1 << 4, /* only while a split or a move is in progress */
	HELP_CONFLICT = 1 << 5, /* only while a file has conflicts */
};

struct help_action {
	const char *section; /* the title of its section */
	const char *name;    /* the action's name, carve.keys.<name> */
	const char *brief;   /* one line for the help of a pane */
	const char *help;    /* at length */
	/*
	 * at length in an editor, whose Message pane is a buffer and :w
	 * writes, or NULL for help
	 */
	const char *editor;
	unsigned where; /* 0: among all keys only */
};

/*
 * Every action in the order of the help, the actions that change something
 * first and moving around last. A section's actions follow each other.
 */
extern const struct help_action help_actions[];
extern const size_t help_nactions;

/* The help of the action name, or NULL. */
const struct help_action *help_of(const char *name);

/* After the sections, in the help of all keys. */
#define HELP_AFTER_CONFLICT_TITLE "After a conflict in fixup-to"
#define HELP_AFTER_CONFLICT                                              \
	"resolve ({edit}), stage the file, then {finish} continues and " \
	"{abort} gives up."

/* where as the letters f d s m o c of git-carve-serve, in out[7]. */
void help_panes(unsigned where, char out[7]);

#endif
