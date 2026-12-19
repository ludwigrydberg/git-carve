// SPDX-License-Identifier: MIT
/*
 * The loop of git-carve-serve: a request read, its operation run (as one
 * undo entry when it changes something) and its answer written. The table
 * of the operations is here.
 */
#include "serve/serve.h"
#include "base/actrace.h"
#include "read/untracked.h"
#include "change/conflictview.h"
#include "serve/requests.h"
#include "serve/fields.h"
#include "ops/undo.h"
#include "base/carvelock.h"
#include "base/catfile.h"
#include "base/config.h"
#include "shared/message.h"
#include "ops/gc.h"
#include "ops/ask.h"
#include "ops/reorder.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <errno.h>

struct op {
	const char *name;
	serve_fn *fn;
	enum op_id id; /* the operation for undo, OPER_NONE for a read */
	/*
	 * the field of the work-tree files it changes, saved for undo, or
	 * "commit" for the files of the commit in field commit
	 */
	const char *files;
	/* the question before it (without yes), and what no says */
	ask_fn *ask;
	const char *declined;
};

/* what no to keeping a HEAD that a check stopped says */

static const struct op ops[] = {
	{ "files", req_files, OPER_NONE, NULL, NULL, NULL },
	{ "status", req_status, OPER_NONE, NULL, NULL, NULL },
	{ "series", req_series, OPER_NONE, NULL, NULL, NULL },
	{ "commit-files", req_commit_files, OPER_NONE, NULL, NULL, NULL },
	{ "commit-message", req_commit_message, OPER_NONE, NULL, NULL, NULL },
	{ "diff", req_diff, OPER_NONE, NULL, NULL, NULL },
	{ "show", req_show, OPER_NONE, NULL, NULL, NULL },
	{ "place", req_place, OPER_NONE, NULL, NULL, NULL },
	{ "blame", req_blame, OPER_NONE, NULL, NULL, NULL },
	{ "message", req_message, OPER_NONE, NULL, NULL, NULL },
	{ "template", req_template, OPER_NONE, NULL, NULL, NULL },
	{ "help", req_help, OPER_NONE, NULL, NULL, NULL },
	{ "set-message", req_set_message, OPER_NONE, NULL, NULL, NULL },
	{ "clear-message", req_clear_message, OPER_NONE, NULL, NULL, NULL },
	{ "stage", req_stage, OPER_STAGE, NULL, NULL, NULL },
	{ "unstage", req_unstage, OPER_UNSTAGE, NULL, NULL, NULL },
	{ "stage-file", req_stage_file, OPER_STAGE_FILE, NULL,
	  ask_stage_file_req, "nothing staged" },
	{ "unstage-file", req_unstage_file, OPER_UNSTAGE_FILE, NULL,
	  ask_unstage_file_req, "nothing unstaged" },
	{ "discard", req_discard, OPER_DISCARD, "paths", ask_discard_req,
	  "not discarded" },
	{ "discard-file", req_discard_file, OPER_DISCARD_FILE, "paths",
	  ask_discard_file_req, "not discarded" },
	{ "remove", req_remove, OPER_REMOVE, "paths", ask_remove_req,
	  "not removed" },
	{ "ignore", req_ignore, OPER_NONE, NULL, ask_ignore_req,
	  "not ignored" },
	{ "resolve", req_resolve, OPER_NONE, NULL, ask_resolve_req,
	  "not resolved" },
	{ "substitute", req_substitute, OPER_SUBSTITUTE, "path", NULL, NULL },
	{ "commit", req_commit, OPER_COMMIT, NULL, ask_commit_req,
	  "nothing rewritten" },
	{ "split", req_split, OPER_SPLIT, NULL, ask_split_req, NULL },
	{ "split-finish", req_split_finish, OPER_SPLIT, NULL, ask_keep_req,
	  KEEP_DECLINED },
	{ "split-abort", req_split_abort, OPER_SPLIT, NULL, ask_split_abort_req,
	  NULL },
	{ "continue", req_continue, OPER_CONTINUE, NULL, ask_keep_req,
	  KEEP_DECLINED },
	{ "abort", req_abort, OPER_ABORT, NULL, ask_abort_req, NULL },
	{ "undo", req_undo, OPER_NONE, NULL, NULL, NULL },
	{ "fixup-to", req_fixup_to, OPER_FIXUP_TO, NULL, ask_fixup_to_req,
	  "nothing moved" },
	{ "fixup", req_fixup, OPER_FIXUP, NULL, NULL, NULL },
	{ "squash-plan", req_squash, OPER_NONE, NULL, NULL, NULL },
	{ "squash", req_squash, OPER_SQUASH, NULL, ask_squash_req,
	  "not squashed" },
	{ "signoff", req_signoff, OPER_SIGNOFF, NULL, ask_signoff_req,
	  "nothing rewritten" },
	{ "trailer-tidy", req_trailer_tidy, OPER_TRAILER_TIDY, NULL,
	  ask_tidy_req, "not tidied" },
	{ "trailer-menu", req_trailer_menu, OPER_NONE, NULL, NULL, NULL },
	{ "trailer", req_trailer, OPER_TRAILER, NULL, ask_trailer_req,
	  "nothing rewritten" },
	{ "squash-into-plan", req_squash_into, OPER_NONE, NULL, NULL, NULL },
	{ "squash-into", req_squash_into, OPER_SQUASH_INTO, NULL,
	  ask_squash_into_req, "nothing rewritten" },
	{ "absorb-plan", req_absorb, OPER_NONE, NULL, NULL, NULL },
	{ "absorb", req_absorb, OPER_ABSORB, NULL, NULL, NULL },
	{ "move", req_move, OPER_MOVE, NULL, ask_move_req,
	  "nothing rewritten" },
	{ "drop", req_drop, OPER_DROP, "paths", ask_drop_req, "not dropped" },
	{ "drop-commit", req_reorder, OPER_DROP_COMMIT, "commit",
	  ask_reorder_req, "not dropped" },
	{ "move-commit", req_reorder, OPER_MOVE_COMMIT, NULL, ask_reorder_req,
	  "nothing moved" },
	{ "edit", req_edit, OPER_EDIT, NULL, ask_edit_req,
	  "nothing rewritten" },
	{ "reword", req_reword, OPER_REWORD, NULL, ask_reword_req,
	  "nothing rewritten" },
	{ "gc", req_gc, OPER_NONE, NULL, ask_gc_req, "not cleaned up" },
};

/* --- running a request -------------------------------------------------- */

/* The operations serve() answers itself, as they keep state of their own. */
static const char *const own_ops[] = {
	"hello",
	"untracked", /* the scan a files request started */
	"conflicts", /* with the numbers of the conflicts */
};

/*
 * hello: the protocol, the repository and the operations. An editor that
 * asks the user the questions (asks) is answered with them from then on.
 */
static int hello(struct repo *r, const struct json_obj *q, bool *asks,
		 struct strbuf *out)
{
	const char *start = repo_config(r, "carve.startPane");
	size_t i;

	start = start ? start : "series";
	*asks = json_get_bool(q, "asks");
	sb_addf(out, ",\"carve\":%d", SERVE_VERSION);
	json_add_field(out, "version", CARVE_VERSION, strlen(CARVE_VERSION));
	json_add_field(out, "top", r->top, strlen(r->top));
	sb_addf(out, ",\"allFiles\":%s,\"signoff\":%s",
		repo_config_bool(r, "carve.allFiles", false) ? "true" : "false",
		config_signoff(r) ? "true" : "false");
	/* the view as the TUI starts it */
	sb_addf(out, ",\"seriesPane\":%s,\"messagePane\":%s",
		repo_config_bool(r, "carve.seriesPane", true) ? "true" :
								"false",
		repo_config_bool(r, "carve.messagePane", true) ? "true" :
								 "false");
	json_add_field(out, "startPane", start, strlen(start));
	/* what the TUI offers and says at startup */
	if (gc_leftovers(r))
		sb_adds(out, ",\"cleanup\":true");
	if (gc_snapshot_kept(r))
		json_add_field(out, "warn", SNAPSHOT_KEPT_MSG,
			       strlen(SNAPSHOT_KEPT_MSG));
	sb_addf(out, ",\"seriesStep\":%ld",
		repo_config_range(r, "carve.seriesStep", 5, 1, 10000));
	sb_adds(out, ",\"ops\":[");
	for (i = 0; i < ARRAY_SIZE(own_ops); i++) {
		if (i)
			sb_addch(out, ',');
		json_add_str(out, own_ops[i], strlen(own_ops[i]));
	}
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
	if (op->files && !strcmp(op->files, "commit")) {
		/* the files of the commit the request names */
		const char *id = need_str(r, q, "commit");

		rc = id ? commit_paths(r, id, &files) : -1;
	} else if (op->files && json_get_list(q, op->files)) {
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

/* A request that asks its question first (op's ask, without yes). */
#define ASKED 2

/*
 * The fields of again that hold the yes to the repository the question
 * was asked about: HEAD, its branch ("" detached) and the index stamp,
 * each where git says it.
 */
static void add_expect(struct repo *r, struct strbuf *again)
{
	char *head = repo_rev(r, "HEAD"), *branch, *index;
	bool known;

	if (head) {
		sb_adds(again, ",\"head\":");
		json_add_str(again, head, strlen(head));
	}
	branch = repo_head_branch(r, &known);
	if (known) {
		sb_adds(again, ",\"branch\":");
		json_add_str(again, branch ? branch : "",
			     branch ? strlen(branch) : 0);
	}
	index = repo_index_mark(r);
	if (index) {
		sb_adds(again, ",\"index\":");
		json_add_str(again, index, strlen(index));
	}
	free(head);
	free(branch);
	free(index);
}

static bool asked(struct repo *r, const struct op *op, const struct json_obj *q,
		  struct strbuf *fields)
{
	struct strbuf a = STRBUF_INIT;
	bool yes = false;

	if (op->ask && !json_get_bool(q, "yes") && op->ask(r, q, &a)) {
		struct strbuf again = STRBUF_INIT;

		/* yes holds for the repository asked about (repo_expect) */
		sb_adds(&again, "{\"yes\":true");
		add_expect(r, &again);
		sb_adds(&again, "}");
		add_ask(fields, &a, again.buf, NULL, NULL, op->declined);
		sb_release(&again);
		yes = true;
	}
	sb_release(&a);
	return yes;
}

/* The answer to q, which ran with rc and gave fields. */
static void answer(struct repo *r, const struct json_obj *q, int rc,
		   const struct strbuf *fields, struct strbuf *out)
{
	const char *id = json_get(q, "id");

	sb_addf(out, "{\"ok\":%s", rc ? "false" : "true");
	if (rc > 0 && rc != ASKED)
		sb_adds(out, ",\"stopped\":true");
	if (id)
		json_add_field(out, "id", id, strlen(id));
	if (rc && rc != ASKED) {
		const char *e = repo_err_text(r);

		json_add_field(out, "err", e, strlen(e));
	}
	if (r->err_detail.len)
		json_add_field(out, "detail", r->err_detail.buf,
			       r->err_detail.len);
	if (r->warn.len)
		json_add_field(out, "warn", r->warn.buf, r->warn.len);
	sb_add(out, sb_str(fields), fields->len);
	sb_adds(out, "}\n");
}

/*
 * untracked: the untracked files of the scan a files request started
 * (untracked "later"), "ready" false while it runs (with wait once it
 * ended). Nothing when none was started.
 */
static int req_untracked(struct repo *r, struct untracked_scan *s,
			 const struct json_obj *q, struct strbuf *out)
{
	struct file_status *fs;
	size_t n;
	int rc;

	if (s->started && untracked_scan_running(s) && json_get_bool(q, "wait"))
		bg_wait(&s->bg);
	if (s->started && untracked_scan_pump(s) == 0) {
		sb_adds(out, ",\"ready\":false");
		return 0;
	}
	if (!s->started) {
		sb_adds(out, ",\"ready\":true,\"files\":[]");
		return 0;
	}
	rc = untracked_scan_take(s, &fs, &n);
	if (rc) {
		free_status(fs, n);
		return repo_err(r, "the untracked-file scan failed");
	}
	sb_adds(out, ",\"ready\":true");
	add_files(out, fs, n);
	free_status(fs, n);
	return 0;
}

/*
 * conflicts: the rows of the conflicted file path as the TUI shows them,
 * each [style, conflict, text] (note, head, ours, base or theirs, the
 * conflict's place from 1 or 0).
 */
static int req_conflicts(struct repo *r, struct conflict_numbers *nums,
			 const struct json_obj *q, struct strbuf *out)
{
	static const char *const styles[] = { "note", "head", "ours", "base",
					      "theirs" };
	const char *path = need_path(r, q, "path");
	struct crow *v;
	size_t n, i;

	if (!path)
		return -1;
	n = conflict_view(nums, path, &v);
	sb_adds(out, ",\"rows\":[");
	for (i = 0; i < n; i++) {
		sb_addf(out, "%s[\"%s\",%zu,", i ? "," : "", styles[v[i].style],
			v[i].num);
		json_add_str(out, v[i].text, strlen(v[i].text));
		sb_addch(out, ']');
	}
	sb_addch(out, ']');
	crows_free(v, n);
	return 0;
}

/*
 * resolve, with the numbers of the conflicts as first shown: conflict n
 * keeps its number when the others are left, and the answer says it as
 * the TUI does.
 */
static int run_resolve(struct repo *r, const struct op *op,
		       struct conflict_numbers *nums, const struct json_obj *q,
		       struct strbuf *out)
{
	const char *path = json_get(q, "path"), *side = json_get(q, "side");
	const char *num = json_get(q, "n");
	size_t nc = 0, k = 0, total = 0;
	struct strbuf m = STRBUF_INIT;
	int n = 0, rc;

	if (path && num && !parse_int(num, NULL, &n) && n > 0) {
		nc = conflicts_in(path);
		k = conflict_number(nums, path, nc, (size_t)n - 1, &total);
	}
	rc = run_op(r, op, q, out);
	if (rc || !path || !side)
		return rc;
	if (k)
		conflict_resolved(nums, path, nc, (size_t)n - 1);
	resolve_message(side, k, total, path, !conflicts_in(path), &m);
	json_add_field(out, "msg", m.buf, m.len);
	sb_release(&m);
	return 0;
}

/* Whether the files request q leaves the untracked files for later. */
static bool later(const struct json_obj *q)
{
	const char *u = json_get(q, "untracked");

	return u && !strcmp(u, "later");
}

/*
 * The undo entries of stages and unstages wait until the requests pause
 * for this long, and are then written together, as in the TUI: an editor
 * that stages line after line does not wait for them each time. Any other
 * change, undo and the end of the input write them first.
 */
#define UNDO_PAUSE_MS 1000

/* Write the undo entries kept back, unless another git carve works. */
static void flush_kept(struct repo *r)
{
	if (!undo_queued(r))
		return;
	if (carve_lock(r, "undo")) {
		/* they wait for the next pause */
		sb_reset(&r->err);
		return;
	}
	if (undo_flush(r))
		fprintf(stderr, "git-carve-serve: " UNDO_FAILED_MSG "\n",
			sb_str(&r->err));
	carve_unlock(r);
	sb_reset(&r->err);
}

/*
 * The next request line from fd into line, the scan read meanwhile so that
 * it never waits for a full pipe, and the undo entries written in a pause.
 * Returns false at the end of the input.
 */
static bool next_request(struct repo *r, int fd, struct strbuf *in,
			 struct strbuf *line, struct untracked_scan *s)
{
	long long since = now_ms();

	for (;;) {
		struct pollfd p[2] = { { .fd = fd, .events = POLLIN } };
		const char *b = sb_str(in);
		const char *nl = in->len ? memchr(b, '\n', in->len) : NULL;
		char buf[65536];
		ssize_t got;
		int np = 1;

		if (nl) {
			size_t k = (size_t)(nl - b) + 1;

			sb_reset(line);
			sb_add(line, in->buf, k);
			memmove(in->buf, in->buf + k, in->len - k);
			in->len -= k;
			in->buf[in->len] = '\0';
			return true;
		}
		/*
		 * While the scan runs it is read too, and the input looked at
		 * every 50 ms, since poll on macOS does not see the end of a
		 * FIFO. While undo entries wait the input is looked at until
		 * the pause. Else the read waits, as for a plain line reader.
		 */
		if (untracked_scan_running(s) || undo_queued(r)) {
			long long left = since + UNDO_PAUSE_MS - now_ms();
			int wait = 50;

			if (undo_queued(r) && left <= 0) {
				flush_kept(r);
				since = now_ms();
				continue;
			}
			if (untracked_scan_running(s))
				p[np++] = (struct pollfd){ .fd = s->bg.fd,
							   .events = POLLIN };
			else if (undo_queued(r))
				wait = (int)left;
			if (poll(p, (nfds_t)np, wait) < 0 && errno != EINTR)
				return false;
			if (np > 1 && p[1].revents)
				untracked_scan_pump(s);
			if (!p[0].revents)
				continue;
		}
		got = read(fd, buf, sizeof(buf));
		if (got < 0 && (errno == EINTR || errno == EAGAIN))
			continue;
		if (got <= 0) {
			/* a last line without its newline */
			if (!in->len)
				return false;
			sb_reset(line);
			sb_add(line, in->buf, in->len);
			sb_reset(in);
			return true;
		}
		sb_add(in, buf, (size_t)got);
	}
}

/* An op for the HEAD the request names, the one its question showed. */
static int run_at_head(struct repo *r, const struct op *op,
		       struct conflict_numbers *nums, const struct json_obj *q,
		       struct strbuf *out)
{
	const char *head, *branch, *index;
	int rc;

	if (want_head(r, q, &head) || want_branch(r, q, &branch) ||
	    want_index(r, q, &index))
		return -1;
	repo_expect(r, head, branch, index);
	r->recorded = false;
	rc = !strcmp(op->name, "resolve") ? run_resolve(r, op, nums, q, out) :
					    run_op(r, op, q, out);
	repo_expect(r, NULL, NULL, NULL);
	/* undo takes it back, for the client to say */
	if (!rc && r->recorded)
		sb_adds(out, ",\"undoable\":true");
	return rc;
}

int serve(struct repo *r, FILE *in, FILE *out)
{
	struct strbuf reply = STRBUF_INIT, fields = STRBUF_INIT;
	struct strbuf inbuf = STRBUF_INIT, req = STRBUF_INIT;
	struct untracked_scan scan = UNTRACKED_SCAN_INIT;
	struct conflict_numbers nums = { 0 };
	bool asks = false;

	/* the entries of stages wait for a pause, see next_request */
	r->undo_defer = true;
	while (next_request(r, fileno(in), &inbuf, &req, &scan)) {
		const char *line = sb_str(&req);
		const char *name = NULL;
		struct action_trace at;
		const struct op *op;
		struct json_obj q;
		int rc;

		sb_reset(&reply);
		sb_reset(&fields);
		sb_reset(&r->err);
		sb_reset(&r->err_detail);
		sb_reset(&r->warn);
		action_begin(&at);
		if (json_read_object(line, &q))
			rc = repo_err(r, "not a request: a JSON object on "
					 "one line");
		else if (!(name = need_str(r, &q, "op")))
			rc = -1;
		else if (!strcmp(name, "hello"))
			rc = hello(r, &q, &asks, &fields);
		else if (!strcmp(name, "untracked"))
			rc = req_untracked(r, &scan, &q, &fields);
		else if (!strcmp(name, "conflicts"))
			rc = req_conflicts(r, &nums, &q, &fields);
		else if (!(op = find_op(name)))
			rc = repo_err(r, "unknown op '%s' (hello lists them)",
				      name);
		else if (asks && asked(r, op, &q, &fields))
			rc = ASKED;
		else
			rc = run_at_head(r, op, &nums, &q, &fields);
		/*
		 * the tracked files are out, the untracked ones come later:
		 * scan says whether their scan started
		 */
		if (!rc && name && !strcmp(name, "files") && later(&q)) {
			bool started = untracked_wanted(r) &&
				       !untracked_scan_start(r, &scan);

			sb_addf(&fields, ",\"scan\":%s",
				started ? "true" : "false");
		}
		rc = repo_git_gone(r, rc);
		answer(r, &q, rc, &fields, &reply);
		action_end(&at, name);
		fwrite(reply.buf, 1, reply.len, out);
		fflush(out);
		json_obj_release(&q);
	}
	flush_kept(r);
	untracked_scan_stop(&scan);
	conflict_numbers_free(&nums);
	sb_release(&inbuf);
	sb_release(&req);
	sb_release(&reply);
	sb_release(&fields);
	return ferror(out) ? -1 : 0;
}
