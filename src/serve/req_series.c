// SPDX-License-Identifier: MIT
/*
 * The operations of git-carve-serve on commits and the series: commit,
 * split, the operation in progress, undo, and the lines moved between
 * commits. A message always comes with the request: no editor runs.
 */
#include "serve/requests.h"
#include "shared/treecheck.h"
#include "shared/commit.h"
#include "shared/message.h"
#include "ops/split.h"
#include "ops/ops.h"
#include "ops/undo.h"
#include "ops/fixup.h"
#include "ops/squash.h"
#include "ops/trailer.h"
#include "ops/people.h"
#include "ops/ask.h"
#include "ops/absorb.h"
#include "ops/move.h"
#include "ops/gc.h"
#include "base/revs.h"
#include "base/catfile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * commit: what is staged, with message, or with draft the message being
 * written. amend amends HEAD. signoff, when given, overrides
 * carve.signoff.
 */
int req_commit(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	bool draft = json_get_bool(q, "draft");
	struct commit_opts o = { 0 };
	char *head;

	o.message = json_get(q, "message");
	o.amend = json_get_bool(q, "amend");
	o.quiet = true;
	o.signoff = json_get(q, "signoff") ? json_get_bool(q, "signoff") :
					     config_signoff(r);
	if (draft == !!o.message || (draft && o.amend))
		return repo_err(r, "a commit takes its message or draft "
				   "(not with amend)");
	if (draft ? commit_draft(r, &o) : carve_commit(r, &o))
		return -1;
	head = repo_rev(r, "HEAD");
	if (head) {
		char msg[64];

		snprintf(msg, sizeof(msg), "committed %.7s", head);
		add_msg(out, msg);
	}
	free(head);
	return 0;
}

/* split: HEAD, or commit, its changes then unstaged. */
int req_split(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	struct split_state st;
	char msg[256];

	if (split_start(r, json_get(q, "commit")))
		return -1;
	split_state_load(r, &st);
	snprintf(msg, sizeof(msg), "%s", SPLIT_STARTED_MSG);
	add_msg(out, msg);
	split_state_release(&st);
	return 0;
}

/* split-finish: the split is done, its commits listed. */
int req_split_finish(struct repo *r, const struct json_obj *q,
		     struct strbuf *out)
{
	struct strbuf made = STRBUF_INIT;
	char msg[64];
	int n;

	if ((json_get_bool(q, "yes") && keep_result(r)) ||
	    split_finish(r, &made)) {
		sb_release(&made);
		return -1;
	}
	n = (int)count_lines(made.buf, made.len);
	snprintf(msg, sizeof(msg), "split finished: %d commit%s", n,
		 n == 1 ? "" : "s");
	add_msg(out, msg);
	sb_release(&made);
	return 0;
}

/* split-abort: everything as before the split (force: also when not). */
int req_split_abort(struct repo *r, const struct json_obj *q,
		    struct strbuf *out)
{
	int rc = split_abort(r, json_get_bool(q, "force"));

	if (rc < 0 && !json_get_bool(q, "force") &&
	    strstr(sb_str(&r->err), "--force"))
		ask_split_abort_after(r, out);
	if (rc >= 0)
		add_msg(out, rc ? "split forgotten, nothing else changed" :
				  "split aborted");
	return rc < 0 ? -1 : 0;
}

/* continue and abort: the operation a rebase drives, after a conflict. */
/* yes: the answer to ask_keep_req, keep the HEAD a check stopped at */
int req_continue(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	return json_get_bool(q, "yes") ? op_continue_keep(r) : op_continue(r);
}

int req_abort(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	return op_abort(r);
}

/* gc: what an interrupted operation left behind removed, as at startup. */
int req_gc(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	struct strbuf done = STRBUF_INIT;
	int rc = carve_gc(r, true, &done);

	if (!rc)
		add_msg(out, "cleaned up");
	sb_release(&done);
	return rc;
}

/* ,"msg":"undid <what it was>" */
static void add_msg_undid(struct strbuf *out, const struct strbuf *done)
{
	struct strbuf m = STRBUF_INIT;

	sb_adds(&m, "undid ");
	undo_words(sb_str(done), &m);
	add_msg(out, m.buf);
	sb_release(&m);
}

/* undo: the newest undo entry reverted (force: also when things moved). */
int req_undo(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	struct strbuf done = STRBUF_INIT;
	int rc = undo_last(r, json_get_bool(q, "force"), &done);

	if (!rc)
		add_msg_undid(out, &done);
	else if (!json_get_bool(q, "force") &&
		 strstr(sb_str(&r->err), "--force"))
		ask_undo_after(r, out);
	sb_release(&done);
	return rc;
}

/*
 * fixup-to: lines into commit, those of the lists paths, sels and
 * expects (as for stage) moved together, or with cached what is staged,
 * with expect the id of all of it (diff with all and cached).
 */
int req_fixup_to(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const char *c = need_str(r, q, "commit");
	struct line_sel *v;
	size_t n = 0;
	char *subj;
	int rc;

	if (!c)
		return -1;
	/* the id changes when the commit is rewritten, the subject stays */
	subj = repo_commit_subject(r, c);
	/* the undo entry says it as the result does, also at a stop */
	request_scope(q, &r->undo_what);
	sb_addf(&r->undo_what, " into \"%s\"", subj ? subj : c);
	if (json_get_bool(q, "cached")) {
		rc = fixup_to_staged(r, c, json_get(q, "expect"));
	} else {
		v = need_lines(r, q, &n);
		rc = v ? fixup_to_lines(r, c, v, n) : -1;
		free(v);
	}
	if (!rc) {
		struct strbuf m = STRBUF_INIT;

		sb_adds(&m, "moved ");
		request_scope(q, &m);
		sb_addf(&m, " into \"%s\"", subj ? subj : c);
		add_msg(out, m.buf);
		sb_release(&m);
	}
	free(subj);
	return rc;
}

/*
 * fixup: a fixup! commit of what is staged for commit, or with amend an
 * amend! commit with message.
 */
int req_fixup(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const char *c = need_str(r, q, "commit");
	struct fixup_opts o = { 0 };

	o.amend = json_get_bool(q, "amend");
	o.message = json_get(q, "message");
	o.quiet = true;
	if (!c)
		return -1;
	if (o.amend != !!o.message)
		return repo_err(r, "an amend! commit takes its message, a "
				   "fixup! commit none");
	if (fixup_commit(r, c, &o))
		return -1;
	add_msg(out,
		o.amend ? "made an amend! commit" : "made a fixup! commit");
	return 0;
}

/*
 * squash and squash-plan: the fixup!, amend! and squash! commits of the
 * series (base.. when given) into their commits, the plan as "plan".
 */
int req_squash(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const char *op = json_get(q, "op");
	struct strbuf plan = STRBUF_INIT;
	struct squash_plan p;
	int rc = 0;

	if (squash_plan(r, json_get(q, "base"), &p))
		return -1;
	squash_describe(&p, &plan);
	json_add_field(out, "plan", sb_str(&plan), plan.len);
	if (op && !strcmp(op, "squash")) {
		rc = squash_run(r, &p);
		sb_reset(&plan);
		squash_summary(&p, &plan);
		if (!rc)
			add_msg(out, plan.buf);
	}
	squash_plan_release(&p);
	sb_release(&plan);
	return rc;
}

/* signoff: your Signed-off-by on the commits, those without it. */
int req_signoff(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const struct argv *ids = json_get_list(q, "commits");
	struct strbuf done = STRBUF_INIT;
	int rc;

	if (!ids || !ids->n)
		return repo_err(r, "signoff needs the commits to sign off");
	rc = commits_signoff(r, (const char *const *)ids->v, ids->n, &done);
	if (!rc)
		add_msg(out, done.buf);
	sb_release(&done);
	return rc;
}

/*
 * trailer-menu: the kinds of the trailer menu, each with what its value
 * is (person, commit, text), and people for a trailer on commits (none
 * for the message being written): you where you is true, their authors,
 * then those of the trailers in the history, the most frequent first.
 */
int req_trailer_menu(struct repo *r, const struct json_obj *q,
		     struct strbuf *out)
{
	static const char *const what[] = { "person", "commit", "text" };
	const struct argv *on = json_get_list(q, "commits");
	struct argv people = ARGV_INIT;
	bool you;
	size_t i;

	if (trailer_people(r, TRAILER_PEOPLE_COMMITS, on ? on->v : NULL,
			   on ? on->n : 0, &people, &you))
		return -1;
	sb_adds(out, ",\"kinds\":[");
	for (i = 0; i < ntrailer_kinds; i++) {
		sb_adds(out, i ? ",{\"token\":" : "{\"token\":");
		json_add_str(out, trailer_kinds[i].token,
			     strlen(trailer_kinds[i].token));
		json_add_field(out, "value", what[trailer_kinds[i].value],
			       strlen(what[trailer_kinds[i].value]));
		sb_addch(out, '}');
	}
	sb_adds(out, "],\"people\":[");
	for (i = 0; i < people.n; i++) {
		if (i)
			sb_addch(out, ',');
		json_add_str(out, people.v[i], strlen(people.v[i]));
	}
	sb_adds(out, you ? "],\"you\":true" : "],\"you\":false");
	argv_clear(&people);
	return 0;
}

/*
 * trailer: the trailer kind with value on the commits (a list), on the
 * message being written (draft), or on text, a message being edited,
 * answered as text.
 */
int req_trailer(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const struct argv *ids = json_get_list(q, "commits");
	const char *text = json_get(q, "text");
	struct strbuf done = STRBUF_INIT;
	struct argv lines = ARGV_INIT;
	int rc;

	rc = trailer_lines(r, json_get(q, "kind"), json_get(q, "value"),
			   &lines);
	if (rc)
		goto out;
	if (text) {
		message_add_lines(text, strlen(text), &lines, &done);
		json_add_field(out, "text", sb_str(&done), done.len);
	} else if (json_get_bool(q, "draft")) {
		rc = draft_add_lines(r, &lines, &done);
	} else if (ids && ids->n) {
		rc = commits_add_lines(r, (const char *const *)ids->v, ids->n,
				       &lines, &done);
	} else {
		rc = repo_err(r, "a trailer goes on commits, the draft or a "
				 "text");
	}
	if (!rc && !text)
		add_msg(out, done.buf);
out:
	argv_clear(&lines);
	sb_release(&done);
	return rc;
}

/*
 * trailer-tidy: the trailer blocks in order on the commits (a list), the
 * message being written (draft) or text, answered as text. With preview
 * the commits' new blocks come as plan and nothing changes.
 */
int req_trailer_tidy(struct repo *r, const struct json_obj *q,
		     struct strbuf *out)
{
	const struct argv *ids = json_get_list(q, "commits");
	struct strbuf done = STRBUF_INIT, pv = STRBUF_INIT;
	bool preview = json_get_bool(q, "preview");
	const char *text = json_get(q, "text");
	int rc = 0;

	if (text) {
		message_tidy(r, text, strlen(text), &done);
		json_add_field(out, "text", sb_str(&done), done.len);
	} else if (json_get_bool(q, "draft")) {
		rc = draft_tidy(r, &done);
	} else if (ids && ids->n) {
		rc = commits_tidy(r, (const char *const *)ids->v, ids->n,
				  preview ? &pv : NULL, &done);
		if (!rc && preview)
			json_add_field(out, "plan", sb_str(&pv), pv.len);
	} else {
		rc = repo_err(r, "a tidy goes on commits, the draft or a text");
	}
	if (!rc && !text)
		add_msg(out, done.buf);
	sb_release(&done);
	sb_release(&pv);
	return rc;
}

/*
 * squash-into: the commits (a list) into target, with message, else all
 * the messages (how squash) or target's. squash-into-plan only answers
 * message, all the messages joined, for an editor to start from, and
 * question, which of the two to take.
 */
int req_squash_into(struct repo *r, const struct json_obj *q,
		    struct strbuf *out)
{
	const char *target = need_str(r, q, "target"), *op = json_get(q, "op");
	const struct argv *ids = json_get_list(q, "commits");
	const char *how = json_get(q, "how");
	struct strbuf text = STRBUF_INIT;
	struct squash_plan p;
	int rc = -1;

	if (!target)
		return -1;
	if (!ids || !ids->n)
		return repo_err(r, "no commits to squash");
	if (squash_into_plan(r, target, (const char *const *)ids->v, ids->n,
			     json_get(q, "message"), &p))
		return -1;
	if (!strcmp(op, "squash-into-plan") ||
	    (how && !strcmp(how, "squash") && !json_get(q, "message"))) {
		if (squash_into_message(r, &p, &text))
			goto out;
		if (!strcmp(op, "squash-into-plan")) {
			json_add_field(out, "message", text.buf, text.len);
			json_add_field(out, "question", ASK_SQUASH_MESSAGE,
				       strlen(ASK_SQUASH_MESSAGE));
			rc = 0;
			goto out;
		}
		squash_into_set_message(r, &p, text.buf);
		sb_reset(&text);
	}
	rc = squash_run(r, &p);
	if (!rc) {
		squash_into_summary(&p, &text);
		add_msg(out, text.buf);
	}
out:
	squash_plan_release(&p);
	sb_release(&text);
	return rc;
}

/*
 * absorb and absorb-plan: each unstaged change into the commit of the
 * series (range when given) that last touched its lines, the plan as
 * "plan" and "moves", how many would move.
 */
int req_absorb(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const char *range = json_get(q, "range"), *op = json_get(q, "op");
	struct strbuf plan = STRBUF_INIT;
	struct absorb_hunk *v;
	int rc = 0, moved;
	char msg[48];
	size_t n;

	if (absorb_plan(r, range, &v, &n))
		return -1;
	absorb_describe(r, v, n, &plan);
	json_add_field(out, "plan", sb_str(&plan), plan.len);
	sb_addf(out, ",\"moves\":%zu", n);
	if (op && !strcmp(op, "absorb")) {
		rc = absorb_apply_plan(r, range, v, n, &moved);
		snprintf(msg, sizeof(msg), "absorbed %d change%s", moved,
			 moved == 1 ? "" : "s");
		if (rc >= 0)
			add_msg(out, msg);
	}
	absorb_plan_free(v, n);
	sb_release(&plan);
	return rc;
}

/* The answer of an operation of move_lines. */
static int moved(int rc, const struct strbuf *msg, struct strbuf *out)
{
	if (!rc)
		add_msg(out, sb_str(msg));
	else if (rc == 1)
		ask_move_after(out);
	return rc;
}

/*
 * move: the lines sel (none: all) of path in commit (or those of the
 * lists paths and sels, all in one rewrite), by how: out (into
 * the work tree), into dest, or as a new commit with message new-after or
 * new-before dest.
 */
int req_move(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const char *how = need_str(r, q, "how");
	struct strbuf msg = STRBUF_INIT;
	struct line_sel *files = NULL;
	struct commit_opts co = { 0 };
	struct move_req m = { 0 };
	char *before = NULL;
	int rc;

	m.commit = need_str(r, q, "commit");
	if (m.commit && json_get_list(q, "paths"))
		m.files = files = need_lines(r, q, &m.nfiles);
	else if (m.commit)
		m.path = need_path(r, q, "path");
	m.sel = json_get(q, "sel");
	m.dest = json_get(q, "dest");
	co.message = json_get(q, "message");
	co.quiet = true;
	co.signoff = config_signoff(r);
	m.co = &co;
	if (!how || (!m.path && !m.files))
		return -1;
	if (!strcmp(how, "out"))
		m.how = MOVE_OUT;
	else if (!strcmp(how, "into"))
		m.how = MOVE_INTO;
	else if (!strcmp(how, "new-after") || !strcmp(how, "new-before"))
		m.how = MOVE_NEW;
	else
		return repo_err(r, "how is out, into, new-after or new-before");
	if (m.how != MOVE_OUT && !m.dest)
		return repo_err(r, "moving %s needs its dest", how);
	if (m.how == MOVE_NEW && !co.message)
		return repo_err(r, "a new commit needs its message");
	if (!strcmp(how, "new-before")) {
		before = commit_before(r, m.dest);
		if (!before)
			return -1;
		m.dest = before;
	}
	rc = moved(move_lines(r, &m, &msg), &msg, out);
	free(before);
	free(files);
	sb_release(&msg);
	return rc;
}

/*
 * drop: the lines sel (none: all) of path out of commit and the work tree,
 * or those of the lists paths and sels.
 */
int req_drop(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	struct strbuf msg = STRBUF_INIT;
	struct line_sel *files = NULL;
	struct move_req m = { 0 };
	int rc;

	m.how = MOVE_DROP;
	m.commit = need_str(r, q, "commit");
	if (m.commit && json_get_list(q, "paths"))
		m.files = files = need_lines(r, q, &m.nfiles);
	else if (m.commit)
		m.path = need_path(r, q, "path");
	m.sel = json_get(q, "sel");
	if (!m.path && !m.files)
		return -1;
	rc = moved(move_lines(r, &m, &msg), &msg, out);
	free(files);
	sb_release(&msg);
	return rc;
}

/* edit: the lines sel of path in commit become text. */
int req_edit(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const char *c = need_str(r, q, "commit");
	const char *path = c ? need_path(r, q, "path") : NULL;
	const char *sel = path ? need_str(r, q, "sel") : NULL;
	const char *text = sel ? need_str(r, q, "text") : NULL;
	struct strbuf msg = STRBUF_INIT;
	int rc;

	if (!text)
		return -1;
	rc = moved(edit_commit_lines(r, c, path, sel, text, strlen(text), &msg),
		   &msg, out);
	sb_release(&msg);
	return rc;
}

/* reword: commit gets message. */
int req_reword(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	struct strbuf msg = STRBUF_INIT;
	struct commit_opts co = { 0 };
	struct move_req m = { 0 };
	int rc;

	m.how = MOVE_REWORD;
	m.commit = need_str(r, q, "commit");
	co.message = m.commit ? need_str(r, q, "message") : NULL;
	co.quiet = true;
	m.co = &co;
	if (!co.message)
		return -1;
	rc = moved(move_lines(r, &m, &msg), &msg, out);
	sb_release(&msg);
	return rc;
}
