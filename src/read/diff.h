/* SPDX-License-Identifier: MIT */
#ifndef CARVE_DIFF_H
#define CARVE_DIFF_H

#include "base/util.h"

struct dline {
	char op;	  /* ' ', '+', '-' */
	int old_no;	  /* 0 if absent on old side */
	int new_no;	  /* 0 if absent on new side */
	const char *text; /* points into fdiff.raw, not NUL terminated */
	size_t len;
	bool no_eol; /* followed by "\ No newline at end of file" */
	bool sel;    /* selected for a partial operation */
};

struct hunk {
	int old_start, old_count, new_start, new_count;
	char *section; /* text after the second @@, may be "" */
	struct dline *lines;
	size_t nlines;
};

struct fdiff {
	char **hdr; /* diff --git, index, mode, rename, ---/+++ */
	size_t nhdr;
	char *old_path; /* unquoted, without prefix, NULL for /dev/null */
	char *new_path;
	struct hunk *hunks;
	size_t nhunks;
	bool binary, is_new, is_deleted, is_rename, mode_only;
	bool mode_change; /* old mode/new mode present */
	bool combined;	  /* diff --cc (unmerged), not line-editable */
	bool zero_context; /* loaded with -U0, which git apply needs --unidiff-zero for */
	bool view_only; /* loaded with -w, which makes it read only */
	char *raw;	/* owns all dline.text */
};

/*
 * Parse unified diff output (possibly several files). On success returns
 * 0 and a newly allocated array in *out. On malformed input returns -1 and
 * describes the problem in *err.
 */
int diff_parse(const char *buf, size_t len, struct fdiff **out, size_t *nout,
	       struct strbuf *err);
void fdiff_free(struct fdiff *fd);
/* A copy of src that owns everything it points to. */
void fdiff_dup(const struct fdiff *src, struct fdiff *dst);
void fdiff_free_array(struct fdiff *fd, size_t n);
/*
 * The blob id of a side of fd from its "index <old>..<new>" line, the new
 * side's or the old one's. NULL without that line.
 */
char *fdiff_blob(const struct fdiff *fd, bool new_side);

/*
 * Whether line-level operations make sense for this diff. If not, *why
 * gets a short human readable reason.
 */
bool fdiff_line_ops(const struct fdiff *fd, const char **why);

/* Undo C-style quoting of a git path (with or without quotes). */
char *unquote_path(const char *s, size_t len);
/* Append path, C-quoted if git would need quoting to read it back. */
void quote_path(struct strbuf *sb, const char *path);

/* Annotated diff with old/new line number columns (git carve diff). */
void diff_annotate(const struct fdiff *fd, struct strbuf *out);

/* The line git writes after a line without a newline. */
#define NO_EOL_MARKER "\\ No newline at end of file\n"

#endif
