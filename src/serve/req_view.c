// SPDX-License-Identifier: MIT
/*
 * The operations of git-carve-serve that only read: the status of the
 * files, the series, a commit, the diffs and the message being written.
 */
#include "serve/requests.h"
#include "read/status.h"
#include "read/untracked.h"
#include "read/diffscan.h"
#include "read/diffjson.h"
#include "change/pathdiff.h"
#include "shared/cdiff.h"
#include "shared/rebase.h"
#include "shared/message.h"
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
	free(branch);
	split_state_release(&st);
	sb_release(&line);
	return 0;
}

/* series: the commits of the series, newest first, and its base. */
int req_series(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	struct strbuf log = STRBUF_INIT;
	const char *p, *end, *l;
	bool first = true;
	char *base = NULL;
	size_t len;

	if (have_head(r) && series_list(r, &log, &base)) {
		sb_release(&log);
		return -1;
	}
	json_add_field(out, "base", base ? base : "", base ? strlen(base) : 0);
	sb_adds(out, ",\"commits\":[");
	p = sb_str(&log);
	end = p + log.len;
	while ((l = next_line(&p, end, &len))) {
		const char *s1 = memchr(l, ' ', len), *s2;

		if (!s1 ||
		    !(s2 = memchr(s1 + 1, ' ', (size_t)(l + len - s1 - 1))))
			continue;
		sb_adds(out, first ? "{\"id\":" : ",{\"id\":");
		first = false;
		json_add_str(out, l, (size_t)(s1 - l));
		json_add_field(out, "short", s1 + 1, (size_t)(s2 - s1 - 1));
		json_add_field(out, "subject", s2 + 1,
			       (size_t)(l + len - s2 - 1));
		sb_addch(out, '}');
	}
	sb_addch(out, ']');
	free(base);
	sb_release(&log);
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

/* The diffs fds (n of them) as "files", each with its id and rows. */
static void add_diffs(const struct fdiff *fds, size_t n, struct strbuf *out)
{
	size_t i;

	sb_adds(out, ",\"files\":[");
	for (i = 0; i < n; i++) {
		const struct fdiff *fd = &fds[i];

		if (i)
			sb_addch(out, ',');
		diff_json(fd, fd->new_path ? fd->new_path : fd->old_path, NULL,
			  out);
	}
	sb_addch(out, ']');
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
 * diff: the unstaged (with cached the staged) diff of path, or with all
 * of every changed file, as the line operations see it.
 */
int req_diff(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	bool cached = json_get_bool(q, "cached");
	struct diff_opts o = DIFF_OPTS_INIT;
	struct strbuf note = STRBUF_INIT;
	struct fdiff *fd = NULL;
	const char *path;
	size_t n = 0;
	int rc;

	if (view_opts(r, q, &o))
		return -1;
	if (json_get_bool(q, "all")) {
		char id[FDIFF_ID_LEN + 1];

		rc = load_diff_all(r, cached, &o, &fd, &n);
		if (!rc) {
			/* the id of all of it, for fixup-to of what is staged */
			fdiffs_id(fd, n, id);
			json_add_field(out, "all_id", id, FDIFF_ID_LEN);
			add_diffs(fd, n, out);
		}
		fdiff_free_array(fd, n);
		return rc;
	}
	path = need_path(r, q, "path");
	if (!path)
		return -1;
	rc = load_path_diff(r, path, cached, &o, &fd, &note);
	if (!rc)
		add_diff(fd, path, &note, out);
	if (fd)
		fdiff_free(fd);
	free(fd);
	sb_release(&note);
	return rc;
}

/* show: the diff of path in commit, or with all of every file it changes. */
int req_show(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	const char *c = need_str(r, q, "commit"), *path;
	struct strbuf note = STRBUF_INIT;
	struct fdiff *fd = NULL;
	size_t n = 0;
	int rc;

	if (!c)
		return -1;
	if (json_get_bool(q, "all")) {
		rc = load_commit_diff_all(r, c, NULL, &fd, &n);
		if (!rc)
			add_diffs(fd, n, out);
		fdiff_free_array(fd, n);
		return rc;
	}
	path = need_path(r, q, "path");
	if (!path)
		return -1;
	rc = load_commit_path_diff(r, c, path, NULL, &fd, &note);
	if (!rc)
		add_diff(fd, path, &note, out);
	if (fd)
		fdiff_free(fd);
	free(fd);
	sb_release(&note);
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
	int rc = commit_template(r, config_signoff(r), &t);

	if (!rc)
		json_add_field(out, "text", sb_str(&t), t.len);
	sb_release(&t);
	return rc;
}
