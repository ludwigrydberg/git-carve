// SPDX-License-Identifier: MIT
/*
 * The loop of git-carve-serve: a request read, its operation run (as one
 * undo entry when it changes something) and its answer written. The table
 * of the operations is here.
 */
#include "serve/serve.h"
#include "serve/requests.h"
#include "ops/undo.h"
#include "base/config.h"
#include "shared/message.h"

#include <stdlib.h>
#include <string.h>

struct op {
	const char *name;
	serve_fn *fn;
	enum op_id id; /* the operation for undo, OPER_NONE for a read */
	/* the field of the work-tree files it changes, saved for undo */
	const char *files;
};

static const struct op ops[] = {
	{ "files", req_files, OPER_NONE, NULL },
	{ "status", req_status, OPER_NONE, NULL },
	{ "series", req_series, OPER_NONE, NULL },
	{ "commit-files", req_commit_files, OPER_NONE, NULL },
	{ "commit-message", req_commit_message, OPER_NONE, NULL },
	{ "diff", req_diff, OPER_NONE, NULL },
	{ "show", req_show, OPER_NONE, NULL },
	{ "message", req_message, OPER_NONE, NULL },
	{ "template", req_template, OPER_NONE, NULL },
	{ "set-message", req_set_message, OPER_NONE, NULL },
	{ "clear-message", req_clear_message, OPER_NONE, NULL },
	{ "stage", req_stage, OPER_STAGE, NULL },
	{ "unstage", req_unstage, OPER_UNSTAGE, NULL },
	{ "stage-file", req_stage_file, OPER_STAGE_FILE, NULL },
	{ "unstage-file", req_unstage_file, OPER_UNSTAGE_FILE, NULL },
	{ "discard", req_discard, OPER_DISCARD, "paths" },
	{ "discard-file", req_discard_file, OPER_DISCARD_FILE, "paths" },
	{ "remove", req_remove, OPER_REMOVE, "paths" },
	{ "ignore", req_ignore, OPER_NONE, NULL },
	{ "resolve", req_resolve, OPER_NONE, NULL },
	{ "substitute", req_substitute, OPER_SUBSTITUTE, "path" },
	{ "commit", req_commit, OPER_COMMIT, NULL },
	{ "split", req_split, OPER_SPLIT, NULL },
	{ "split-finish", req_split_finish, OPER_SPLIT, NULL },
	{ "split-abort", req_split_abort, OPER_SPLIT, NULL },
	{ "continue", req_continue, OPER_CONTINUE, NULL },
	{ "abort", req_abort, OPER_ABORT, NULL },
	{ "undo", req_undo, OPER_NONE, NULL },
	{ "fixup-to", req_fixup_to, OPER_FIXUP_TO, NULL },
	{ "fixup", req_fixup, OPER_FIXUP, NULL },
	{ "squash-plan", req_squash, OPER_NONE, NULL },
	{ "squash", req_squash, OPER_SQUASH, NULL },
	{ "absorb-plan", req_absorb, OPER_NONE, NULL },
	{ "absorb", req_absorb, OPER_ABSORB, NULL },
	{ "move", req_move, OPER_MOVE, NULL },
	{ "drop", req_drop, OPER_DROP, "paths" },
	{ "edit", req_edit, OPER_EDIT, NULL },
	{ "reword", req_reword, OPER_REWORD, NULL },
};

/* --- running a request -------------------------------------------------- */

/* hello: the protocol, the repository and the operations. */
static int hello(struct repo *r, struct strbuf *out)
{
	size_t i;

	sb_addf(out, ",\"carve\":%d", SERVE_VERSION);
	json_add_field(out, "version", CARVE_VERSION, strlen(CARVE_VERSION));
	json_add_field(out, "top", r->top, strlen(r->top));
	sb_addf(out, ",\"allFiles\":%s,\"signoff\":%s",
		repo_config_bool(r, "carve.allFiles", true) ? "true" : "false",
		config_signoff(r) ? "true" : "false");
	sb_adds(out, ",\"ops\":[\"hello\"");
	for (i = 0; i < ARRAY_SIZE(ops); i++) {
		sb_addch(out, ',');
		json_add_str(out, ops[i].name, strlen(ops[i].name));
	}
	sb_addch(out, ']');
	return 0;
}

struct call {
	const struct op *op;
	const struct json_obj *q;
	struct strbuf *out;
};

static int call_op(struct repo *r, void *arg)
{
	struct call *c = arg;

	return c->op->fn(r, c->q, c->out);
}

/* What the undo entry of q says it was: its commit, paths and lines. */
static void describe(const struct json_obj *q, struct strbuf *what)
{
	static const char *const keys[] = { "commit", "path", "paths", "sel" };
	size_t i, j;

	for (i = 0; i < ARRAY_SIZE(keys); i++) {
		const struct argv *l = json_get_list(q, keys[i]);
		const char *s = json_get(q, keys[i]);

		for (j = 0; l && j < l->n; j++)
			sb_addf(what, "%s%s", what->len ? " " : "", l->v[j]);
		if (s)
			sb_addf(what, "%s%s", what->len ? " " : "", s);
	}
	if (what->len > 80) {
		what->len = 80;
		what->buf[80] = '\0';
	}
}

static int run_op(struct repo *r, const struct op *op, const struct json_obj *q,
		  struct strbuf *out)
{
	struct strbuf what = STRBUF_INIT;
	struct call c = { op, q, out };
	struct argv files = ARGV_INIT;
	int rc = 0;

	/* the files are checked before undo reads them */
	if (op->files && json_get_list(q, op->files)) {
		const struct argv *l = need_paths(r, q, op->files);
		size_t i;

		for (i = 0; l && i < l->n; i++)
			argv_push(&files, l->v[i]);
		rc = l ? 0 : -1;
	} else if (op->files) {
		/* the one path of a request that has no list of them */
		const char *p = need_path(
			r, q, strcmp(op->files, "paths") ? op->files : "path");

		if (p)
			argv_push(&files, p);
		rc = p ? 0 : -1;
	}
	if (!rc) {
		describe(q, &what);
		rc = undo_run(r, op->id, (const char *const *)files.v, files.n,
			      sb_str(&what), call_op, &c);
	}
	argv_clear(&files);
	sb_release(&what);
	return rc;
}

static const struct op *find_op(const char *name)
{
	size_t i;

	for (i = 0; i < ARRAY_SIZE(ops); i++)
		if (!strcmp(ops[i].name, name))
			return &ops[i];
	return NULL;
}

/* The answer to q, which ran with rc and gave fields. */
static void answer(struct repo *r, const struct json_obj *q, int rc,
		   const struct strbuf *fields, struct strbuf *out)
{
	const char *id = json_get(q, "id");

	sb_addf(out, "{\"ok\":%s", rc ? "false" : "true");
	if (rc > 0)
		sb_adds(out, ",\"stopped\":true");
	if (id)
		json_add_field(out, "id", id, strlen(id));
	if (rc)
		json_add_field(out, "err", r->err.len ? r->err.buf : "failed",
			       r->err.len ? r->err.len : 6);
	if (r->err_detail.len)
		json_add_field(out, "detail", r->err_detail.buf,
			       r->err_detail.len);
	if (r->warn.len)
		json_add_field(out, "warn", r->warn.buf, r->warn.len);
	sb_add(out, sb_str(fields), fields->len);
	sb_adds(out, "}\n");
}

int serve(struct repo *r, FILE *in, FILE *out)
{
	struct strbuf reply = STRBUF_INIT, fields = STRBUF_INIT;
	char *line = NULL;
	size_t cap = 0;

	while (getline(&line, &cap, in) > 0) {
		const struct op *op;
		struct json_obj q;
		const char *name;
		int rc;

		sb_reset(&reply);
		sb_reset(&fields);
		sb_reset(&r->err);
		sb_reset(&r->err_detail);
		sb_reset(&r->warn);
		if (json_read_object(line, &q))
			rc = repo_err(r, "not a request: a JSON object on "
					 "one line");
		else if (!(name = need_str(r, &q, "op")))
			rc = -1;
		else if (!strcmp(name, "hello"))
			rc = hello(r, &fields);
		else if (!(op = find_op(name)))
			rc = repo_err(r, "unknown op '%s' (hello lists them)",
				      name);
		else
			rc = run_op(r, op, &q, &fields);
		answer(r, &q, rc, &fields, &reply);
		fwrite(reply.buf, 1, reply.len, out);
		fflush(out);
		json_obj_release(&q);
	}
	free(line);
	sb_release(&reply);
	sb_release(&fields);
	return ferror(out) ? -1 : 0;
}
