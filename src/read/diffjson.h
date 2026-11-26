/* SPDX-License-Identifier: MIT */
#ifndef CARVE_DIFFJSON_H
#define CARVE_DIFFJSON_H

#include "read/diff.h"

/* A diff for editors: its id and its rows as JSON. */

#define FDIFF_ID_LEN 16

/*
 * The id of the changed lines of fd: their sides, numbers and text, and
 * whether a newline ends them. The context lines and the hunks are left
 * out, so a view with other context (-U, -W) has the same id. out gets
 * FDIFF_ID_LEN hex digits and a NUL.
 */
void fdiff_id(const struct fdiff *fd, char *out);
/*
 * The id of the n diffs of fds together (their paths and ids), such as
 * every staged change. Also FDIFF_ID_LEN hex digits.
 */
void fdiffs_id(const struct fdiff *fds, size_t n, char *out);

/*
 * fd as a JSON object: "path", "id", "lineops" (and "why" without them),
 * "note" if note is not NULL (a rename, a copy), "head" (git's header
 * lines) and "hunks", each with "old", "new", "section" and "rows". A row
 * is [op, old, new, text, no_eol] with the numbers 0 where a side has no
 * line.
 */
void diff_json(const struct fdiff *fd, const char *path, const char *note,
	       struct strbuf *out);

#endif
