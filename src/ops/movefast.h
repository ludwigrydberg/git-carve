/* SPDX-License-Identifier: MIT */
#ifndef CARVE_MOVEFAST_H
#define CARVE_MOVEFAST_H

#include "base/git.h"
#include "ops/move.h"

/*
 * A move of lines out of a commit of the series (out, drop), into another
 * (into) or a new one (new), or the commit's lines as you edited them
 * (edit), made on trees instead of through a rebase: the commit
 * changed with the patches of move.c (shared/treeedit.h), the commits
 * after it replayed with git replay, the branch moved, and the files of
 * the move, the only ones that differ between the tips, restored from the
 * new tip into the index and (drop, edit) the work tree. The work tree's other
 * changes stay where they are.
 *
 * It takes the rebase's place only where it does the same: git 2.44 or
 * newer, HEAD on a branch, no commit signing, no post-rewrite hook or
 * notes.rewriteRef (which the rebase serves), plain text files, every
 * commit replayed without a conflict and none left empty, the tip's tree
 * the one the move must make, and the files it changes clean.
 */
struct move_fast {
	enum move_how how; /* any but MOVE_REWORD */
	const char *head;  /* HEAD */
	const char *commit;
	const char *dest; /* MOVE_INTO, MOVE_NEW */
	long dc, dd;	  /* their depths below HEAD, 0 for HEAD */
	const char *rem, *add;
	size_t remlen, addlen;
	const char *const *paths;
	size_t npaths;
	/*
	 * MOVE_NEW: the new commit's message into out, asked for once the
	 * commits around it are made and checked, as it may open the editor
	 * (editor)
	 */
	int (*message)(struct repo *r, void *ctx, struct strbuf *out);
	void *ctx;
	bool editor;
};

/*
 * Returns 0 when done, 1 when the rebase has to do it (nothing changed,
 * r->err says why), -1 on errors (nothing changed).
 */
int move_fast(struct repo *r, const struct move_fast *f);

/*
 * A new message msg for commit, an older one than head, on trees as
 * move_fast does: commit itself again, the commits after it replayed, the
 * branch moved. The index and the work tree stay. The rebase does it
 * where git commit would do more than a cleanup of the message: hooks of
 * yours, commit.cleanup, an encoding, a comment character of its choice.
 * With msg NULL or empty the editor opens on the commit's message, in
 * COMMIT_EDITMSG as for git commit. Returns as move_fast.
 */
int reword_fast(struct repo *r, const char *head, const char *commit,
		const char *msg);

/*
 * fixup-to on trees: target, an older commit than head, again with tree
 * (its tree with the staged change), the commits after it replayed. The
 * new tip, which must have the tree want, goes into new_tip. Nothing else
 * changes: the caller moves the branch. Returns as move_fast.
 */
int fixup_fast(struct repo *r, const char *head, const char *target,
	       const char *tree, const char *want, struct strbuf *new_tip);

/*
 * Land a change made on trees: HEAD moves from head to new_tip, and the
 * files paths, the only ones that differ between them, are restored from
 * new_tip into the index and, but for how "out", the work tree. Refused
 * (1) where your changes touch them. A cut off one is finished or undone
 * by move_fast_recover. how is "out", "drop" or "edit". Returns as
 * move_fast.
 */
int move_fast_land(struct repo *r, const char *how, const char *head,
		   const char *new_tip, const char *const *paths,
		   size_t npaths);

/* Whether a move_fast was cut off, its state left behind. */
bool move_fast_pending(struct repo *r);
/*
 * A move_fast cut off finished or undone: when the branch moved already it
 * is done (*done set), else the files it changed are as they were.
 */
int move_fast_recover(struct repo *r, bool *done);

#endif
