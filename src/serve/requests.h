/* SPDX-License-Identifier: MIT */
#ifndef CARVE_REQUESTS_H
#define CARVE_REQUESTS_H

#include "serve/serve.h"
#include "serve/fields.h"
#include "read/status.h"

/* The operations of git-carve-serve, its table in serve.c. */

/* req_view.c, what only reads */
serve_fn req_files, req_status, req_series, req_commit_files, req_diff,
	req_show, req_message, req_template, req_commit_message;
/* fs as the "files" field of an answer. */
void add_files(struct strbuf *out, const struct file_status *fs, size_t n);

/* req_change.c, the work tree and the index */
serve_fn req_stage, req_unstage, req_stage_file, req_unstage_file, req_discard,
	req_discard_file, req_remove, req_ignore, req_resolve, req_substitute,
	req_set_message, req_clear_message;

/* req_series.c, commits and the series */
serve_fn req_commit, req_split, req_split_finish, req_split_abort, req_continue,
	req_abort, req_undo, req_fixup_to, req_fixup, req_squash, req_absorb,
	req_move, req_drop, req_edit, req_reword;

#endif
