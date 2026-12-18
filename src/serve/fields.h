/* SPDX-License-Identifier: MIT */
#ifndef CARVE_FIELDS_H
#define CARVE_FIELDS_H

#include "base/git.h"
#include "base/json.h"
#include "change/batch.h"

/* The fields of requests and answers, for the operations (req_*.c). */

/* The string field key of q, or NULL with an error when it has none. */
const char *need_str(struct repo *r, const struct json_obj *q, const char *key);
/*
 * The path field key of q, relative to the top: NULL with an error when
 * it is missing, absolute or goes up.
 */
const char *need_path(struct repo *r, const struct json_obj *q,
		      const char *key);
/*
 * The HEAD an answer holds for, the "head" of again (repo_expect): 0 with
 * *head NULL without one, 0 with it set to a full commit id, -1 with the
 * message for anything else.
 */
int want_head(struct repo *r, const struct json_obj *q, const char **head);
/*
 * The same for the "branch" of again, HEAD's branch ("" detached), and
 * its "index", the stamp of the index (repo_index_stamp).
 */
int want_branch(struct repo *r, const struct json_obj *q, const char **branch);
int want_index(struct repo *r, const struct json_obj *q, const char **index);
/* The same for the list field key, with at least one path. */
const struct argv *need_paths(struct repo *r, const struct json_obj *q,
			      const char *key);
/*
 * The selections of several files: the lists paths, sels (an empty one is
 * the whole file) and expects (the diff ids, "" for none), one of each per
 * file. NULL with an error when they do not fit, else *n of them, to be
 * freed (the strings are q's).
 */
struct line_sel *need_lines(struct repo *r, const struct json_obj *q,
			    size_t *n);
/* ,"msg":"text" for what an operation says it did. */
void add_msg(struct strbuf *out, const char *text);

#endif
