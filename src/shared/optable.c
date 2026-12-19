// SPDX-License-Identifier: MIT
/*
 * The table of operations (optable.h). Undo looks names up here, also the
 * names in entries written before.
 */
#include "shared/optable.h"

#include <string.h>

const struct op_info op_table[NOPERS] = {
	[OPER_NONE] = { "", UNDO_NONE, false },
	[OPER_ABORT] = { "abort", UNDO_INDEX, false },
	[OPER_ABSORB] = { "absorb", UNDO_INDEX, false },
	[OPER_AMEND] = { "commit --amend", UNDO_INDEX, false },
	[OPER_COMMIT] = { "commit", UNDO_INDEX, false },
	[OPER_CONTINUE] = { "continue", UNDO_INDEX, false },
	[OPER_DEFER] = { "defer", UNDO_INDEX, false },
	[OPER_DISCARD] = { "discard", UNDO_WORKTREE, false },
	[OPER_DISCARD_FILE] = { "discard-file", UNDO_WORKTREE, false },
	[OPER_DROP] = { "drop", UNDO_WORKTREE, false },
	[OPER_DROP_COMMIT] = { "drop-commit", UNDO_WORKTREE, false },
	[OPER_EDIT] = { "edit", UNDO_INDEX, false },
	[OPER_FIXUP] = { "fixup", UNDO_INDEX, false },
	[OPER_FIXUP_TO] = { "fixup-to", UNDO_INDEX, false },
	[OPER_MOVE] = { "move", UNDO_INDEX, false },
	[OPER_MOVE_COMMIT] = { "move-commit", UNDO_INDEX, false },
	[OPER_REMOVE] = { "remove", UNDO_WORKTREE, false },
	[OPER_REWORD] = { "reword", UNDO_INDEX, false },
	[OPER_SET_STAGED] = { "set-staged", UNDO_INDEX, true },
	[OPER_SIGNOFF] = { "signoff", UNDO_INDEX, false },
	[OPER_SPLIT] = { "split", UNDO_INDEX, false },
	[OPER_SQUASH] = { "squash", UNDO_INDEX, false },
	[OPER_SQUASH_INTO] = { "squash-into", UNDO_INDEX, false },
	[OPER_STAGE] = { "stage", UNDO_INDEX, true },
	[OPER_STAGE_FILE] = { "stage-file", UNDO_INDEX, true },
	[OPER_STAGE_MOVE] = { "stage-move", UNDO_INDEX, false },
	[OPER_SUBSTITUTE] = { "substitute", UNDO_WORKTREE, false },
	[OPER_TRAILER] = { "trailer", UNDO_INDEX, false },
	[OPER_TRAILER_TIDY] = { "trailer-tidy", UNDO_INDEX, false },
	[OPER_UNSTAGE] = { "unstage", UNDO_INDEX, true },
	[OPER_UNSTAGE_FILE] = { "unstage-file", UNDO_INDEX, true },
	[OPER_UNSTAGE_MOVE] = { "unstage-move", UNDO_INDEX, false },
};

enum op_id op_by_name(const char *name)
{
	size_t i;

	for (i = 1; name && i < NOPERS; i++)
		if (!strcmp(op_table[i].name, name))
			return (enum op_id)i;
	return OPER_NONE;
}
