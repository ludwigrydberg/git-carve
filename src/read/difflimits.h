/* SPDX-License-Identifier: MIT */
#ifndef CARVE_READ_DIFFLIMITS_H
#define CARVE_READ_DIFFLIMITS_H
/*
 * Which diffs a frontend does not load as they are: those of files that
 * carve.skipDiff names, whole files (new, untracked, deleted) over
 * carve.maxFileSize, and diffs of more lines than carve.diffLimit. The
 * notes that say so name the keys as {load-diff}, for the frontend to put
 * its own keys in.
 */
#include "base/git.h"

struct diff_limits {
	long lines;	/* carve.diffLimit, 0 for none */
	long file_size; /* carve.maxFileSize, 0 for none */
	char **skip;	/* carve.skipDiff, patterns as path_matches() reads */
	size_t nskip;
};

/* From the configuration. Unset, skip is the tag files editors make. */
void diff_limits_load(struct repo *r, struct diff_limits *l);
void diff_limits_release(struct diff_limits *l);

/*
 * The size of the whole file the diff of path is (status x and y, the
 * staged diff with cached): the work-tree file of a new or untracked one,
 * the blob of a deleted or staged new one. -1 when the diff is not of a
 * whole file. Only the size is read, never the content.
 */
long whole_file_size(struct repo *r, const char *path, char x, char y,
		     bool cached);

/*
 * Why the diff of path is not loaded as a note into out ("(not loaded:
 * carve.skipDiff ...)"), size being whole_file_size. false to load it.
 */
bool diff_skip_note(const struct diff_limits *l, const char *path, long size,
		    struct strbuf *out);
/* The note for a diff stopped at l's line limit. */
void diff_limit_note(const struct diff_limits *l, struct strbuf *out);

#endif
