/* SPDX-License-Identifier: MIT */
#ifndef CARVE_REQUESTS_H
#define CARVE_REQUESTS_H

#include "serve/serve.h"
#include "serve/fields.h"
#include "read/status.h"

/* The operations of git-carve-serve, its table in serve.c. */

/* req_view.c, what only reads */
serve_fn req_files, req_status, req_series, req_commit_files, req_diff,
	req_show, req_message, req_template, req_commit_message, req_help;
/* fs as the "files" field of an answer. */
void add_files(struct strbuf *out, const struct file_status *fs, size_t n);

/* req_open.c, what E opens */
serve_fn req_place, req_blame;

/* req_ask.c, the questions before an operation (ops/ask.h) */
typedef bool ask_fn(struct repo *r, const struct json_obj *q, struct strbuf *a);
ask_fn ask_keep_req, ask_split_req, ask_split_abort_req, ask_abort_req,
	ask_fixup_to_req, ask_stage_file_req, ask_unstage_file_req,
	ask_discard_req, ask_discard_file_req, ask_remove_req, ask_ignore_req,
	ask_resolve_req, ask_drop_req, ask_squash_req, ask_gc_req, ask_tidy_req,
	ask_move_req, ask_edit_req, ask_reword_req, ask_squash_into_req,
	ask_trailer_req, ask_signoff_req, ask_commit_req, ask_reorder_req;
/*
 * A question in an answer: with again the fields to send the request
 * again with on yes, with no the request to send on no (and kept what to
 * say on yes), and declined what to say on no.
 */
void add_ask(struct strbuf *out, const struct strbuf *ask, const char *again,
	     const char *no, const char *kept, const char *declined);
/* What a fixup-to request moves, as move_scope words it (req_ask.c). */
void request_scope(const struct json_obj *q, struct strbuf *out);
/* The questions after a refusal or a stop (req_ask.c). */
void ask_undo_after(struct repo *r, struct strbuf *out);
void ask_split_abort_after(struct repo *r, struct strbuf *out);
void ask_move_after(struct strbuf *out);

/* req_change.c, the work tree and the index */
serve_fn req_stage, req_unstage, req_stage_file, req_unstage_file, req_discard,
	req_discard_file, req_remove, req_ignore, req_resolve, req_substitute,
	req_set_message, req_clear_message;

/* req_series.c, commits and the series */
serve_fn req_commit, req_split, req_split_finish, req_split_abort, req_continue,
	req_abort, req_undo, req_fixup_to, req_fixup, req_squash, req_absorb,
	req_move, req_drop, req_edit, req_reword, req_squash_into, req_gc,
	req_signoff, req_trailer, req_trailer_menu, req_trailer_tidy;

/* req_reorder.c, a whole commit dropped or moved */
serve_fn req_reorder;

#endif
