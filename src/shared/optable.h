/* SPDX-License-Identifier: MIT */
#ifndef CARVE_OPTABLE_H
#define CARVE_OPTABLE_H

#include "base/util.h"

/*
 * The operations that change the index, HEAD, refs or the work tree, one
 * entry each. The CLI names its command by the operation and the TUI its
 * keys, and undo records the name. The names are written into undo
 * entries and stay as they are.
 */

/*
 * How undo records an operation. Not at all, with the index and HEAD, or
 * with the files of the work tree it changes saved first.
 */
enum undo_kind { UNDO_NONE, UNDO_INDEX, UNDO_WORKTREE };

enum op_id {
	OPER_NONE, /* not an operation, such as diff or show */
	OPER_ABORT,
	OPER_ABSORB,
	OPER_AMEND,
	OPER_COMMIT,
	OPER_CONTINUE,
	OPER_DEFER,
	OPER_DISCARD,
	OPER_DISCARD_FILE,
	OPER_DROP,
	OPER_DROP_COMMIT,
	OPER_EDIT,
	OPER_FIXUP,
	OPER_FIXUP_TO,
	OPER_MOVE,
	OPER_MOVE_COMMIT,
	OPER_REMOVE,
	OPER_REWORD,
	OPER_SET_STAGED,
	OPER_SIGNOFF,
	OPER_SPLIT,
	OPER_SQUASH,
	OPER_SQUASH_INTO,
	OPER_STAGE,
	OPER_STAGE_FILE,
	OPER_STAGE_MOVE,
	OPER_SUBSTITUTE,
	OPER_TRAILER,
	OPER_TRAILER_TIDY,
	OPER_UNSTAGE,
	OPER_UNSTAGE_FILE,
	OPER_UNSTAGE_MOVE,
	NOPERS
};

struct op_info {
	const char *name; /* the CLI command, and the name in undo entries */
	enum undo_kind undo;
	bool index_only; /* changes the index and nothing else */
};

extern const struct op_info op_table[NOPERS];

/* The operation of that name, or OPER_NONE when there is none. */
enum op_id op_by_name(const char *name);

#endif
