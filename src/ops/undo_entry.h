/* SPDX-License-Identifier: MIT */
#ifndef CARVE_UNDO_ENTRY_H
#define CARVE_UNDO_ENTRY_H

#include "base/util.h"

/* An undo entry, as undo.c records it in a commit's message. */

/*
 * A work-tree file saved for undo, as blob and mode, or "-" when it is
 * absent.
 */
struct undo_file {
	char *path;
	char *blob;
	char *mode; /* "100644", "100755", "120000" or "-" */
	bool ita;   /* before: an intent-to-add entry, which no tree holds */
};

/*
 * HEAD and index as seen by undo ("-" for an unborn HEAD), and for
 * commands that change the work tree the files they may change.
 */
struct undo_state {
	char *head;
	char *index; /* tree id, NULL when it cannot be written (a conflict) */
	char *stamp; /* the index file's checksum then, if known */
	struct undo_file *files;
	size_t nfiles;
	/*
	 * For a resolved conflict (undo_conflict_begin), the index entries
	 * of its path as "<mode> <blob> <stage>" separated by ",", or "-"
	 * for none
	 */
	char *stages;
	/*
	 * Set by the caller before undo_begin when the command is a line
	 * stage or unstage and nothing else, with no intent-to-add and no
	 * move. Its entry may then be the patch it applies instead of the
	 * index before it.
	 */
	bool as_patch;
};

struct undo_entry {
	char *ref;
	int seq;
	char *op;   /* "stage", "commit", "split", ... */
	char *what; /* arguments, for the list */
	struct undo_state before, after;
	int pending_seq; /* for pending, the last entry before it began */
	long time;	 /* committer time, seconds */
	/* for a line stage or unstage, the patch it applied */
	char *patch;
	bool patch_reverse, patch_zero;
};

void undo_state_release(struct undo_state *st);
/* Build and parse an entry's commit message. */
void undo_format(const char *op, const char *what,
		 const struct undo_state *before,
		 const struct undo_state *after, int pending_seq,
		 struct strbuf *out);
int undo_parse(const char *commit_obj, size_t len, struct undo_entry *e);
void undo_entry_release(struct undo_entry *e);
/* Free n entries, as undo_list gives them. */
void undo_list_free(struct undo_entry *e, size_t n);
/*
 * What undo_last took back (done, "op what") in words for its message:
 * a move as "the move of 2 lines of a.c into ...", the rest as it is.
 */
void undo_words(const char *done, struct strbuf *out);

#endif
