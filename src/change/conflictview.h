/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CHANGE_CONFLICTVIEW_H
#define CARVE_CHANGE_CONFLICTVIEW_H
/*
 * A conflicted file as a frontend shows it: a note, then each conflict
 * with its sides, which take-ours and take-theirs resolve one at a time.
 * The notes name the keys as {take-ours}, for the frontend to put its own
 * keys in.
 */
#include "base/git.h"

#include <stdbool.h>

enum { CROW_NOTE, CROW_HEAD, CROW_OURS, CROW_BASE, CROW_THEIRS };

/* A row of the view, its CROW_ style and its conflict's place (from 1). */
struct crow {
	char *text;
	int style;
	size_t num;
};

/* The numbers the conflicts of a file had when it was first shown. */
struct cnum {
	char *path;
	size_t total;
	bool *done;
};

struct conflict_numbers {
	struct cnum *v;
	size_t n;
};

/* The rows of the unmerged work-tree file path. */
size_t conflict_view(struct conflict_numbers *nums, const char *path,
		     struct crow **out);
void crows_free(struct crow *v, size_t n);
/*
 * The number conflict i of the nc left in path had when the file was
 * first shown, and in *total how many there were then.
 */
size_t conflict_number(struct conflict_numbers *nums, const char *path,
		       size_t nc, size_t i, size_t *total);
/* Conflict i of path was taken ours or theirs. Its number stays used. */
void conflict_resolved(struct conflict_numbers *nums, const char *path,
		       size_t nc, size_t i);
void conflict_numbers_free(struct conflict_numbers *nums);
/* How many conflicts the work-tree file path has. */
size_t conflicts_in(const char *path);
/*
 * What taking side did: conflict num of total (num 0: the whole file),
 * and whether that resolved the file, which is then staged.
 */
void resolve_message(const char *side, size_t num, size_t total,
		     const char *path, bool staged, struct strbuf *out);

#endif
