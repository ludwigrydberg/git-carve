// SPDX-License-Identifier: MIT
/*
 * The operations of git-carve-serve that only read: the status of the
 * files, the series, a commit, the diffs and the message being written.
 */
#include "serve/requests.h"
#include "shared/trailers.h"
#include "shared/message.h"
#include "read/status.h"
#include "read/untracked.h"
#include "read/difflimits.h"
#include "base/catfile.h"
#include "base/config.h"
#include "read/diffscan.h"
#include "read/diffjson.h"
#include "change/pathdiff.h"
#include "shared/cdiff.h"
#include "ops/help.h"
#include "shared/rebase.h"
#include "ops/ops.h"
#include "ops/split.h"
#include "base/revs.h"

#include <stdlib.h>
#include <string.h>

void add_files(struct strbuf *out, const struct file_status *fs, size_t n)
{
	size_t i;

	sb_adds(out, ",\"files\":[");
	for (i = 0; i < n; i++) {
		const struct file_status *f = &fs[i];
		const char *from = f->from_x ? f->from_x : f->from_y;

		sb_adds(out, i ? ",{\"path\":" : "{\"path\":");
		json_add_str(out, f->path, strlen(f->path));
		sb_addf(out, ",\"x\":\"%c\",\"y\":\"%c\",\"unmerged\":%s", f->x,
			f->y, f->unmerged ? "true" : "false");
		if (from)
			json_add_field(out, "from", from, strlen(from));
		sb_addch(out, '}');
	}
	sb_addch(out, ']');
}

/*
 * files: the status of every changed file. With untracked "later" or "no"
 * only the tracked ones (serve.c starts the scan for later).
 * With reread the configuration is read again first, as the TUI's F5 does.
 */
int req_files(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const char *u = json_get(q, "untracked");
	bool tracked = u && (!strcmp(u, "later") || !strcmp(u, "no"));
	struct file_status *fs = NULL;
	size_t n = 0;

	if (json_get_bool(q, "reread"))
		repo_config_drop(r);
	if (load_status_mode(r, !tracked, &fs, &n))
		return -1;
	add_files(out, fs, n);
	free_status(fs, n);
	return 0;
}

/*
 * status: what is in progress, "split" when it is a split, and the
 * branch HEAD is on (from the HEAD file, empty when detached or unknown).
 */
int req_status(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	struct strbuf line = STRBUF_INIT;
	struct split_state st;
	bool known;
	char *branch = repo_head_branch(r, &known);

	split_state_load(r, &st);
	op_status_line(r, &line);
	sb_addf(out, ",\"split\":%s", st.active ? "true" : "false");
	json_add_field(out, "line", sb_str(&line), line.len);
	json_add_field(out, "branch", branch ? branch : "",
		       branch ? strlen(branch) : 0);
	if (op_status_keys(r))
		json_add_field(out, "keys", op_status_keys(r),
			       strlen(op_status_keys(r)));
	free(branch);
	split_state_release(&st);
	sb_release(&line);
	return 0;
}

/*
 * What is wrong with the trailers of a line of series_list's, as TR_*: 0
 * for a merge and for a line of another log.
 */
static unsigned line_trailers(const char *l, size_t len, const char *me)
{
	const char *end = l + len, *e = memchr(l, 0x1f, len), *t;
	unsigned bad;
	char *block;

	t = e ? memchr(e + 1, 0x1f, (size_t)(end - e - 1)) : NULL;
	if (!t || memchr(e + 1, ' ', (size_t)(t - e - 1)))
		return 0;
	block = xstrndup(t + 1, (size_t)(end - t - 1));
	bad = trailers_problems(block, me);
	free(block);
	return bad;
}

/*
 * Whether a commit of series_list's log has me's Signed-off-by, or the
 * configuration asks for it, so a missing one counts (trailers_shown).
 */
static bool series_signs(struct repo *r, const struct strbuf *log,
			 const char *me)
{
	const char *p = sb_str(log), *end = p + log->len, *l;
	size_t len;

	if (!me)
		return false;
	if (config_signoff(r))
		return true;
	while ((l = next_line(&p, end, &len))) {
		const char *e = memchr(l, 0x1f, len);
		const char *t =
			e ? memchr(e + 1, 0x1f, (size_t)(l + len - e - 1)) :
			    NULL;

		if (t && !memchr(e + 1, ' ', (size_t)(t - e - 1)) &&
		    !(line_trailers(l, len, me) & TR_NO_SIGNOFF))
			return true;
	}
	return false;
}

/* The trailers field of a line of series_list's: what is wrong. */
static void add_trailers(const char *l, size_t len, const char *me, bool signs,
			 struct strbuf *out)
{
	unsigned bad = trailers_shown(line_trailers(l, len, me), signs);

	if (bad)
		json_add_field(out, "trailers", trailers_what(bad),
			       strlen(trailers_what(bad)));
}

/*
 * The commits of a git log --format="%H %h %s" as the JSON list key, or
 * of series_list's with the trailers field as me signs off (signs as
 * trailers_shown has it).
 */
static void add_commits(const char *key, const struct strbuf *log,
			const char *me, bool signs, struct strbuf *out)
{
	const char *p = sb_str(log), *end = p + log->len, *l;
	bool first = true;
	size_t len;

	sb_addf(out, ",\"%s\":[", key);
	while ((l = next_line(&p, end, &len))) {
		const char *s1 = memchr(l, ' ', len), *s2;

		if (!s1 ||
		    !(s2 = memchr(s1 + 1, ' ', (size_t)(l + len - s1 - 1))))
			continue;
		sb_adds(out, first ? "{\"id\":" : ",{\"id\":");
		first = false;
		json_add_str(out, l, (size_t)(s1 - l));
		const char *e =
			memchr(s2 + 1, 0x1f, (size_t)(l + len - s2 - 1));

		json_add_field(out, "short", s1 + 1, (size_t)(s2 - s1 - 1));
		json_add_field(out, "subject", s2 + 1,
			       (size_t)((e ? e : l + len) - s2 - 1));
		if (e)
			add_trailers(l, len, me, signs, out);
		sb_addch(out, '}');
	}
	sb_addch(out, ']');
}

/*
 * series: the commits of the series, newest first, and with below that
 * many first-parent commits under it as older, as the TUI loads them a
 * step at a time past the range.
 */
int req_series(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	struct strbuf log = STRBUF_INIT, older = STRBUF_INIT;
	const char *below = json_get(q, "below");
	char *base = NULL, *me;
	int n = 0;

	if (below && (parse_int(below, NULL, &n) || n < 0))
		return repo_err(r, "below is a number of commits, not '%s'",
				below);
	if (have_head(r) && series_list(r, &log, &base)) {
		sb_release(&log);
		return -1;
	}
	if (n > 0 && have_head(r))
		series_older(r, &log, n, &older);
	json_add_field(out, "base", base ? base : "", base ? strlen(base) : 0);
	me = signoff_line(r);
	sb_reset(&r->err); /* no identity: nothing marked */
	add_commits("commits", &log, me, series_signs(r, &log, me), out);
	if (n > 0)
		add_commits("older", &older, NULL, false, out);
	free(me);
	free(base);
	sb_release(&log);
	sb_release(&older);
	return 0;
}

/* commit-files: the files commit changes, as the Commit section has them. */
int req_commit_files(struct repo *r, const struct json_obj *q,
		     struct strbuf *out)
{
	const char *c = need_str(r, q, "commit");
	struct cfile *f = NULL;
	size_t n = 0, i;

	if (!c || commit_files(r, c, &f, &n))
		return -1;
	sb_adds(out, ",\"files\":[");
	for (i = 0; i < n; i++) {
		sb_addf(out, "%s{\"status\":\"%c\"", i ? "," : "", f[i].status);
		json_add_field(out, "path", f[i].path, strlen(f[i].path));
		if (f[i].from)
			json_add_field(out, "from", f[i].from,
				       strlen(f[i].from));
		sb_addch(out, '}');
	}
	sb_addch(out, ']');
	cfiles_free(f, n);
	return 0;
}

/* commit-message: the message of commit. */
int req_commit_message(struct repo *r, const struct json_obj *q,
		       struct strbuf *out)
{
	const char *c = need_str(r, q, "commit");
	struct strbuf msg = STRBUF_INIT;

	if (!c || repo_commit_message(r, c, &msg)) {
		sb_release(&msg);
		return c ? repo_err(r, "no commit '%s'", c) : -1;
	}
	json_add_field(out, "text", sb_str(&msg), msg.len);
	sb_release(&msg);
	return 0;
}

/* The display options of q: context, function_context, ignore_ws. */
static int view_opts(struct repo *r, const struct json_obj *q,
		     struct diff_opts *o)
{
	const char *ctx = json_get(q, "context");

	if (ctx && (parse_int(ctx, NULL, &o->context) || o->context < 0))
		return repo_err(r, "context is a number of lines, not '%s'",
				ctx);
	o->function_context = json_get_bool(q, "function_context");
	o->ignore_ws = json_get_bool(q, "ignore_ws");
	return 0;
}

/* One file's diff as "files", with its note. */
static void add_diff(const struct fdiff *fd, const char *path,
		     const struct strbuf *note, struct strbuf *out)
{
	sb_adds(out, ",\"files\":[");
	if (fd)
		diff_json(fd, path, note->len ? note->buf : NULL, out);
	sb_addch(out, ']');
}

/*
 * The limits of a diff request: none with force (load-diff), else those
 * of the configuration, git stopped at their line limit (ten times that
 * for all files, whose files then get their own limit).
 */
static void request_limits(struct repo *r, const struct json_obj *q, bool all,
			   struct diff_limits *l, struct diff_opts *o,
			   enum run_stop *stop)
{
	if (json_get_bool(q, "force"))
		return;
	diff_limits_load(r, l);
	if (l->lines > 0)
		o->lim.max_lines = (size_t)l->lines * (all ? 10 : 1);
	o->lim.stopped = stop;
	if (all) {
		o->exclude = l->skip;
		o->nexclude = l->nskip;
	}
}

/*
 * Why a diff is not loaded as "not_loaded" (with "files" empty): its file
 * is skipped, or git was stopped at the line limit.
 */
static bool not_loaded(const struct diff_limits *l, enum run_stop stop,
		       bool all, struct strbuf *out)
{
	struct strbuf t = STRBUF_INIT;

	if (stop != RUN_LIMIT)
		return false;
	if (all)
		sb_addf(&t,
			"(the diffs of all files are more than %ld lines, over "
			"10 x carve.diffLimit: {all-files} shows one file "
			"at a time)",
			l->lines);
	else
		diff_limit_note(l, &t);
	sb_adds(out, ",\"files\":[]");
	json_add_field(out, "not_loaded", t.buf, t.len);
	sb_release(&t);
	return true;
}

/*
 * The diffs fds of all files, each over the line limit as a note, without
 * its rows and with "limited".
 */
static void add_limited(const struct diff_limits *l, const struct fdiff *fds,
			size_t n, struct strbuf *out)
{
	struct strbuf note = STRBUF_INIT;
	size_t i, h;

	sb_adds(out, ",\"files\":[");
	for (i = 0; i < n; i++) {
		struct fdiff fd = fds[i];
		long total = 0;

		for (h = 0; h < fd.nhunks; h++)
			total += (long)fd.hunks[h].nlines;
		sb_reset(&note);
		if (l->lines > 0 && total > l->lines) {
			/* the file without its rows, the note instead */
			diff_limit_note(l, &note);
			fd.nhunks = 0;
		}
		if (i)
			sb_addch(out, ',');
		diff_json(&fd, fd.new_path ? fd.new_path : fd.old_path,
			  note.len ? note.buf : NULL, out);
		if (note.len) {
			/* in the object diff_json just closed */
			out->len--;
			sb_adds(out, ",\"limited\":true}");
		}
	}
	sb_addch(out, ']');
	sb_release(&note);
}

/* A diff skipped, by its name or as a whole file over the size limit. */
static bool skipped(const struct diff_limits *l, const char *path, long size,
		    struct strbuf *out)
{
	struct strbuf t = STRBUF_INIT;

	if (!diff_skip_note(l, path, size, &t)) {
		sb_release(&t);
		return false;
	}
	sb_adds(out, ",\"files\":[]");
	json_add_field(out, "not_loaded", t.buf, t.len);
	sb_release(&t);
	return true;
}

static char letter(const struct json_obj *q, const char *key)
{
	const char *v = json_get(q, key);

	return v && *v ? *v : ' ';
}

/*
 * diff: the unstaged (with cached the staged) diff of path, or with all
 * of every changed file, as the line operations see it. x and y, the
 * file's status, tell a whole file to measure. Unless force, a diff over
 * the limits of the configuration comes as not_loaded.
 */
int req_diff(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	bool cached = json_get_bool(q, "cached");
	bool force = json_get_bool(q, "force");
	struct diff_opts o = DIFF_OPTS_INIT;
	bool all = json_get_bool(q, "all");
	struct strbuf note = STRBUF_INIT;
	struct diff_limits lim = { 0 };
	enum run_stop stop = RUN_DONE;
	struct fdiff *fd = NULL;
	const char *path = NULL;
	long size = -1;
	size_t n = 0;
	int rc;

	if (view_opts(r, q, &o))
		return -1;
	request_limits(r, q, all, &lim, &o, &stop);
	if (all) {
		char id[FDIFF_ID_LEN + 1];

		rc = load_diff_all(r, cached, &o, &fd, &n);
		if (!rc && !not_loaded(&lim, stop, true, out)) {
			/* the id of all of it, for fixup-to of what is staged */
			fdiffs_id(fd, n, id);
			json_add_field(out, "all_id", id, FDIFF_ID_LEN);
			add_limited(&lim, fd, n, out);
		}
		fdiff_free_array(fd, n);
		diff_limits_release(&lim);
		return rc;
	}
	path = need_path(r, q, "path");
	rc = path ? 0 : -1;
	if (!rc && !force && lim.file_size > 0)
		size = whole_file_size(r, path, letter(q, "x"), letter(q, "y"),
				       cached);
	if (!rc && (force || !skipped(&lim, path, size, out))) {
		rc = load_path_diff(r, path, cached, &o, &fd, &note);
		if (!rc && !not_loaded(&lim, stop, false, out))
			add_diff(fd, path, &note, out);
	}
	if (fd)
		fdiff_free(fd);
	free(fd);
	sb_release(&note);
	diff_limits_release(&lim);
	return rc;
}

/*
 * show: the diff of path in commit, or with all of every file it changes,
 * with the limits of diff (status, A or D, tells a whole file).
 */
int req_show(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	struct strbuf note = STRBUF_INIT, spec = STRBUF_INIT;
	const char *c = need_str(r, q, "commit"), *path;
	bool force = json_get_bool(q, "force");
	struct diff_opts o = DIFF_OPTS_INIT;
	bool all = json_get_bool(q, "all");
	struct diff_limits lim = { 0 };
	enum run_stop stop = RUN_DONE;
	struct fdiff *fd = NULL;
	long size = -1;
	size_t n = 0;
	int rc;

	if (!c)
		return -1;
	request_limits(r, q, all, &lim, &o, &stop);
	if (all) {
		rc = load_commit_diff_all(r, c, &o, &fd, &n);
		if (!rc && !not_loaded(&lim, stop, true, out))
			add_limited(&lim, fd, n, out);
		fdiff_free_array(fd, n);
		diff_limits_release(&lim);
		return rc;
	}
	path = need_path(r, q, "path");
	rc = path ? 0 : -1;
	if (!rc && !force && lim.file_size > 0 && letter(q, "status") == 'A')
		sb_addf(&spec, "%s:%s", c, path);
	else if (!rc && !force && lim.file_size > 0 &&
		 letter(q, "status") == 'D')
		sb_addf(&spec, "%s^:%s", c, path);
	if (spec.len)
		size = repo_size(r, spec.buf);
	if (!rc && (force || !skipped(&lim, path, size, out))) {
		rc = load_commit_path_diff(r, c, path, &o, &fd, &note);
		if (!rc && !not_loaded(&lim, stop, false, out))
			add_diff(fd, path, &note, out);
	}
	if (fd)
		fdiff_free(fd);
	free(fd);
	sb_release(&note);
	sb_release(&spec);
	diff_limits_release(&lim);
	return rc;
}

/* message: the message being written, which the TUI shows too. */
int req_message(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	struct strbuf t = STRBUF_INIT;
	int rc = draft_read(r, &t);

	if (!rc)
		json_add_field(out, "text", sb_str(&t), t.len);
	sb_release(&t);
	return rc;
}

/* template: how a new message starts (a split's message, a prefix). */
int req_template(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	struct strbuf t = STRBUF_INIT;
	char cc;
	int rc = commit_template(r, config_signoff(r), &t, &cc);

	if (!rc) {
		json_add_field(out, "text", sb_str(&t), t.len);
		json_add_field(out, "comment", &cc, 1);
	}
	sb_release(&t);
	return rc;
}

/*
 * help: the help of every action (ops/help.h) in its order, with the long
 * description an editor has, and the text after the sections.
 */
int req_help(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	size_t i;

	sb_adds(out, ",\"actions\":[");
	for (i = 0; i < help_nactions; i++) {
		const struct help_action *h = &help_actions[i];
		const char *d = h->editor ? h->editor : h->help;
		char panes[7];

		help_panes(h->where, panes);
		sb_adds(out, i ? ",{\"section\":" : "{\"section\":");
		json_add_str(out, h->section, strlen(h->section));
		json_add_field(out, "name", h->name, strlen(h->name));
		json_add_field(out, "brief", h->brief, strlen(h->brief));
		json_add_field(out, "help", d, strlen(d));
		json_add_field(out, "panes", panes, strlen(panes));
		sb_addch(out, '}');
	}
	sb_addch(out, ']');
	json_add_field(out, "after_title", HELP_AFTER_CONFLICT_TITLE,
		       strlen(HELP_AFTER_CONFLICT_TITLE));
	json_add_field(out, "after", HELP_AFTER_CONFLICT,
		       strlen(HELP_AFTER_CONFLICT));
	return 0;
}
