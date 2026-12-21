// SPDX-License-Identifier: MIT
/*
 * The questions git-carve-serve has the editor ask before an operation,
 * those of the TUI (ops/ask.h): a request without yes that needs one is
 * answered with it, and the editor sends it again with yes.
 */
#include "serve/requests.h"
#include "ops/ask.h"
#include "ops/split.h"
#include "ops/squash.h"
#include "ops/trailer.h"

#include "base/catfile.h"

#include <stdlib.h>
#include <string.h>

void add_ask(struct strbuf *out, const struct strbuf *ask, const char *again,
	     const char *no, const char *kept, const char *declined)
{
	json_add_field(out, "ask", ask->buf, ask->len);
	if (again)
		sb_addf(out, ",\"again\":%s", again);
	if (no)
		sb_addf(out, ",\"no\":%s", no);
	if (kept)
		json_add_field(out, "kept", kept, strlen(kept));
	if (declined)
		json_add_field(out, "declined", declined, strlen(declined));
}

/* The paths of q (paths, else path) as "a.c, b.c". */
static void path_names(const struct json_obj *q, struct strbuf *out)
{
	const struct argv *p = json_get_list(q, "paths");
	size_t i;

	if (!p || !p->n) {
		sb_adds(out, json_get(q, "path") ? json_get(q, "path") : "");
		return;
	}
	for (i = 0; i < p->n; i++)
		sb_addf(out, "%s%s", i ? ", " : "", p->v[i]);
}

static size_t count_paths(const struct json_obj *q)
{
	const struct argv *p = json_get_list(q, "paths");

	return p ? p->n : json_get(q, "path") ? 1 : 0;
}

/* How many changed lines the request's sel or sels name. */
static size_t request_lines(const struct json_obj *q)
{
	const struct argv *s = json_get_list(q, "sels");
	size_t i, n = 0;

	if (!s)
		return sel_lines(json_get(q, "sel"));
	for (i = 0; i < s->n; i++)
		n += sel_lines(s->v[i]);
	return n;
}

void request_scope(const struct json_obj *q, struct strbuf *out)
{
	const struct argv *p = json_get_list(q, "paths");
	const struct argv *s = json_get_list(q, "sels");
	size_t i, whole = 0;

	for (i = 0; s && i < s->n; i++)
		whole += !*s->v[i];
	move_scope(out, json_get_bool(q, "cached"), request_lines(q), whole,
		   p && p->n ? p->v[0] : NULL, count_paths(q));
}

bool ask_split_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	char *head = repo_rev(r, "HEAD^{commit}");
	const char *c = json_get(q, "commit");
	char *oid = c ? repo_rev(r, c) : NULL;

	ask_split(r, oid && head && strcmp(oid, head) ? oid : NULL, 0, a);
	free(head);
	free(oid);
	return true;
}

bool ask_split_abort_req(struct repo *r, const struct json_obj *q,
			 struct strbuf *a)
{
	if (json_get_bool(q, "force"))
		return false;
	ask_split_abort(r, a);
	return true;
}

/* continue and split-finish at a HEAD a check stopped: keep it? */
bool ask_keep_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	return ask_keep(r, a);
}

bool ask_abort_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	sb_adds(a, ASK_SERIES_ABORT);
	return true;
}

/* Before a rewrite of commit and those above it. */
static bool ask_one(struct repo *r, const char *what, const char *commit,
		    struct strbuf *a)
{
	struct rewrite w = { what, &commit, 1, NULL, false, false, NULL, 0 };

	return commit && ask_rewrite_commits(r, &w, a);
}

bool ask_fixup_to_req(struct repo *r, const struct json_obj *q,
		      struct strbuf *a)
{
	struct split_state st;
	bool split;

	split_state_load(r, &st);
	split = st.active;
	split_state_release(&st);
	if (!split) {
		struct strbuf what = STRBUF_INIT;
		bool asks;

		sb_adds(&what, "Move ");
		request_scope(q, &what);
		sb_adds(&what, " into");
		asks = ask_one(r, what.buf, json_get(q, "commit"), a);
		sb_release(&what);
		return asks;
	}
	ask_split_fixup(r, 0, a);
	return true;
}

bool ask_move_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	const char *how = json_get(q, "how"), *c = json_get(q, "commit");
	bool out = how && !strcmp(how, "out");
	struct rewrite w = { out ? REWRITE_OUT : REWRITE_MOVE,
			     &c,
			     1,
			     out ? NULL : json_get(q, "dest"),
			     how && !strcmp(how, "new-after"),
			     false,
			     NULL,
			     0 };

	/* lines into an older commit, or a new one: the rewrite starts there */
	return c && ask_rewrite_commits(r, &w, a);
}

/* Before an amend: only on a branch for CI (carve.rewritableRemote). */
bool ask_commit_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	return json_get_bool(q, "amend") &&
	       ask_rewrite_head(r, REWRITE_AMEND, a);
}

bool ask_edit_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	return ask_one(r, REWRITE_EDIT, json_get(q, "commit"), a);
}

bool ask_reword_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	return ask_one(r, REWRITE_REWORD, json_get(q, "commit"), a);
}

/* Before squashing commits into target: target and those above it. */
bool ask_squash_into_req(struct repo *r, const struct json_obj *q,
			 struct strbuf *a)
{
	const struct argv *ids = json_get_list(q, "commits");
	const char *target = json_get(q, "target");
	struct rewrite w = { "Squash", &target, 1, NULL, false, false, NULL, 0 };

	if (!target || !ids || !ids->n)
		return false;
	/* the commits squashed named too, from the same log */
	w.from = (const char *const *)ids->v;
	w.nfrom = ids->n;
	return ask_rewrite_commits(r, &w, a);
}

/*
 * Before lines (NULL: your Signed-off-by) go on commits, about those whose
 * message changes. None, or none that changes: no question, the request
 * says so. An error is for the request to tell.
 */
static bool ask_commits(struct repo *r, const char *what,
			const struct argv *lines, const struct json_obj *q,
			struct strbuf *a)
{
	struct rewrite w = { what, NULL, 0, NULL, false, true, NULL, 0 };
	const struct argv *ids = json_get_list(q, "commits");
	struct argv want = ARGV_INIT;
	bool ask = false;
	int rc;

	if (!ids || !ids->n)
		return false;
	rc = lines ? commits_lines_wanted(r, (const char *const *)ids->v,
					  ids->n, lines, &want) :
		     commits_signoff_wanted(r, (const char *const *)ids->v,
					    ids->n, &want);
	if (!rc && want.n) {
		w.ids = (const char *const *)want.v;
		w.n = want.n;
		ask = ask_rewrite_commits(r, &w, a);
	}
	sb_reset(&r->err);
	argv_clear(&want);
	return ask;
}

bool ask_trailer_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	struct argv lines = ARGV_INIT;
	bool ask = !trailer_lines(r, json_get(q, "kind"), json_get(q, "value"),
				  &lines) &&
		   ask_commits(r, REWRITE_TRAILER, &lines, q, a);

	sb_reset(&r->err);
	argv_clear(&lines);
	return ask;
}

bool ask_signoff_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	return ask_commits(r, REWRITE_SIGNOFF, NULL, q, a);
}

bool ask_stage_file_req(struct repo *r, const struct json_obj *q,
			struct strbuf *a)
{
	return ask_bulk(count_paths(q), false, json_get_bool(q, "filtered"), a);
}

bool ask_unstage_file_req(struct repo *r, const struct json_obj *q,
			  struct strbuf *a)
{
	return ask_bulk(count_paths(q), true, json_get_bool(q, "filtered"), a);
}

bool ask_discard_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	ask_discard_lines(request_lines(q), a);
	return true;
}

bool ask_discard_file_req(struct repo *r, const struct json_obj *q,
			  struct strbuf *a)
{
	struct strbuf names = STRBUF_INIT;

	path_names(q, &names);
	ask_discard_file(names.buf, json_get(q, "from"),
			 json_get_bool(q, "untracked"), a);
	sb_release(&names);
	return true;
}

bool ask_remove_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	struct strbuf names = STRBUF_INIT;

	path_names(q, &names);
	ask_remove(names.buf, a);
	sb_release(&names);
	return true;
}

bool ask_ignore_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	const struct argv *p = json_get_list(q, "paths");

	if (!p || !p->n)
		return false;
	ask_ignore(p->v[0], a);
	return true;
}

bool ask_resolve_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	const char *path = json_get(q, "path"), *side = json_get(q, "side");

	if (json_get(q, "n") || !path || !side)
		return false;
	ask_take_side(!strcmp(side, "theirs"), path, a);
	return true;
}

bool ask_drop_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	/* below HEAD the question of the rewrite says it all */
	if (ask_one(r, REWRITE_DROP, json_get(q, "commit"), a))
		return true;
	ask_drop(count_paths(q) == 1 && request_lines(q) == 1, a);
	return true;
}

bool ask_gc_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	sb_adds(a, ASK_CLEAN_LEFTOVERS);
	return true;
}

bool ask_squash_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	struct squash_plan p;

	/* no plan: the squash itself says why */
	if (squash_plan(r, json_get(q, "base"), &p)) {
		sb_reset(&r->err);
		return false;
	}
	ask_squash(r, &p, a);
	squash_plan_release(&p);
	return true;
}

/*
 * Before a tidy of commits: the new blocks, as the TUI shows them. None
 * for the message being written or text, or with nothing to tidy.
 */
bool ask_tidy_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	const struct argv *ids = json_get_list(q, "commits");
	struct strbuf pv = STRBUF_INIT, msg = STRBUF_INIT;
	bool ask;

	if (!ids || !ids->n || json_get_bool(q, "preview"))
		return false;
	/* no preview: the tidy itself says why */
	if (commits_tidy(r, (const char *const *)ids->v, ids->n, &pv, &msg)) {
		sb_reset(&r->err);
		ask = false;
	} else {
		ask = pv.len > 0;
	}
	if (ask)
		ask_tidy(&pv, a);
	sb_release(&pv);
	sb_release(&msg);
	return ask;
}

/*
 * After the request failed: undo refused as things moved on, the split
 * abort refused (--force in the refusal), or a move stopped on a conflict.
 * The refusal stays in err for an editor that does not ask.
 */
void ask_undo_after(struct repo *r, struct strbuf *out)
{
	struct strbuf a = STRBUF_INIT;

	ask_undo_force(sb_str(&r->err), &a);
	add_ask(out, &a, "{\"force\":true}", NULL, NULL, "not undone");
	sb_release(&a);
}

void ask_split_abort_after(struct repo *r, struct strbuf *out)
{
	struct strbuf a = STRBUF_INIT;

	ask_split_abort_force(sb_str(&r->err), &a);
	add_ask(out, &a, "{\"force\":true}", NULL, NULL, NULL);
	sb_release(&a);
}

void ask_move_after(struct strbuf *out)
{
	struct strbuf a = STRBUF_INIT;

	sb_adds(&a, ASK_MOVE_CONFLICT);
	add_ask(out, &a, NULL, "{\"op\":\"abort\",\"yes\":true}",
		MOVE_CONFLICT_KEPT, MOVE_CONFLICT_GIVEN_UP);
	sb_release(&a);
}
