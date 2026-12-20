// SPDX-License-Identifier: MIT
/* The commands that change older commits of the series. */
#include "cli/cmds/history.h"
#include "ops/absorb.h"
#include "ops/blame.h"
#include "read/diff.h"
#include "base/git.h"
#include "change/index.h"
#include "change/patch.h"
#include "ops/move.h"
#include "ops/split.h"
#include "shared/message.h"
#include "ops/ops.h"
#include "read/status.h"
#include "base/catfile.h"
#include "base/revs.h"
#include "ops/fixup.h"
#include "ops/defer.h"
#include "ops/squash.h"
#include "ops/reorder.h"
#include "read/diffload.h"
#include "read/selection.h"
#include "cli/args.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

int cmd_move(struct repo *r, int argc, char **argv)
{
	const char *into = NULL, *after = NULL, *before = NULL, *m = NULL,
		   *file = NULL, *pos[3] = { NULL, NULL, NULL };
	struct strbuf msg = STRBUF_INIT, text = STRBUF_INIT;
	struct commit_opts co = { 0 };
	struct move_req req = { 0 };
	char *path, *dest = NULL;
	static const char u[] =
		"move <commit> <path> [<sel>] (--out | --into <commit> | "
		"--new-after <commit> | --new-before <commit>) "
		"[-m <msg> | -F <file>]";
	bool out = false;
	const struct opt opts[] = {
		{ "--out", NULL, NULL, &out },
		{ "--into", NULL, &into, NULL },
		{ "--new-after", NULL, &after, NULL },
		{ "--new-before", NULL, &before, NULL },
		{ "--message", "-m", &m, NULL },
		{ "--file", "-F", &file, NULL },
		{ NULL, NULL, NULL, NULL },
	};
	int rc;
	int np;

	np = parse_args(r, argc, argv, opts, pos, 3, u);

	if (np < 0)
		return -1;
	if (np < 2 || out + !!into + !!after + !!before != 1 || (m && file))
		return usage_err(r, u);
	path = path_arg(r, pos[1]);
	if (!path)
		return -1;
	if (file && read_file(strcmp(file, "-") ? file : "/dev/stdin", &text)) {
		free(path);
		return repo_err(r, "cannot read %s", file);
	}
	co.message = file ? sb_str(&text) : m;
	co.quiet = true;
	co.signoff = config_signoff(r);
	req.how = out ? MOVE_OUT : into ? MOVE_INTO : MOVE_NEW;
	req.commit = pos[0];
	req.path = path;
	req.sel = pos[2];
	req.co = &co;
	if (before) {
		dest = commit_before(r, before);
		if (!dest) {
			free(path);
			sb_release(&text);
			return -1;
		}
	}
	req.dest = into ? into : after ? after : dest;
	rc = move_lines(r, &req, &msg);
	if (rc == 0)
		printf("%s\n", msg.buf);
	free(path);
	free(dest);
	sb_release(&msg);
	sb_release(&text);
	return rc ? -1 : 0;
}

int cmd_drop(struct repo *r, int argc, char **argv)
{
	static const char u[] = "drop <commit> <path> [<sel>]";
	const char *pos[3] = { NULL, NULL, NULL };
	struct strbuf msg = STRBUF_INIT;
	struct move_req req = { 0 };
	char *path;
	int rc;
	int np;

	np = parse_args(r, argc, argv, NULL, pos, 3, u);

	if (np < 0)
		return -1;
	if (np < 2)
		return usage_err(r, u);
	path = path_arg(r, pos[1]);
	if (!path)
		return -1;
	req.how = MOVE_DROP;
	req.commit = pos[0];
	req.path = path;
	req.sel = pos[2];
	rc = move_lines(r, &req, &msg);
	if (rc == 0)
		printf("%s\n", msg.buf);
	free(path);
	sb_release(&msg);
	return rc ? -1 : 0;
}

int cmd_reword(struct repo *r, int argc, char **argv)
{
	static const char u[] = "reword <commit> [-m <msg> | -F <file>]";
	const char *m = NULL, *file = NULL, *pos[1] = { NULL };
	const struct opt opts[] = {
		{ "--message", "-m", &m, NULL },
		{ "--file", "-F", &file, NULL },
		{ NULL, NULL, NULL, NULL },
	};
	struct strbuf msg = STRBUF_INIT, text = STRBUF_INIT;
	struct commit_opts co = { 0 };
	struct move_req req = { 0 };
	int rc;
	int np;

	np = parse_args(r, argc, argv, opts, pos, 1, u);

	if (np < 0)
		return -1;
	if (np != 1 || (m && file))
		return usage_err(r, u);
	if (file && read_file(strcmp(file, "-") ? file : "/dev/stdin", &text))
		return repo_err(r, "cannot read %s", file);
	co.message = file ? sb_str(&text) : m;
	co.quiet = true;
	req.how = MOVE_REWORD;
	req.commit = pos[0];
	req.co = &co;
	rc = move_lines(r, &req, &msg);
	if (rc == 0)
		printf("%s\n", msg.buf);
	sb_release(&msg);
	sb_release(&text);
	return rc ? -1 : 0;
}

int cmd_edit(struct repo *r, int argc, char **argv)
{
	struct strbuf blob = STRBUF_INIT, text = STRBUF_INIT, msg = STRBUF_INIT;
	static const char u[] = "edit <commit> <path> <sel> <file> "
				"(- = stdin; --print: show the lines)";
	const char *pos[4] = { NULL, NULL, NULL, NULL };
	struct region rg = { 0, 0, STRBUF_INIT };
	bool print = false;
	const struct opt opts[] = {
		{ "--print", NULL, NULL, &print },
		{ NULL, NULL, NULL, NULL },
	};
	int rc = -1;
	char *path;
	int np;

	np = parse_args(r, argc, argv, opts, pos, 4, u);

	if (np < 0)
		return -1;
	if (np != (print ? 3 : 4))
		return usage_err(r, u);
	path = path_arg(r, pos[1]);
	if (!path)
		return -1;
	if (print) {
		rc = commit_region(r, pos[0], path, pos[2], &rg, &blob);
		if (!rc)
			fwrite(rg.text.buf ? rg.text.buf : "", 1, rg.text.len,
			       stdout);
		goto out;
	}
	if (read_file(strcmp(pos[3], "-") ? pos[3] : "/dev/stdin", &text)) {
		repo_err(r, "cannot read %s", pos[3]);
		goto out;
	}
	rc = edit_commit_lines(r, pos[0], path, pos[2], sb_str(&text), text.len,
			       &msg);
	if (rc == 0)
		printf("%s\n", msg.buf);
	rc = rc ? -1 : 0;
out:
	free(path);
	region_release(&rg);
	sb_release(&blob);
	sb_release(&text);
	sb_release(&msg);
	return rc;
}

int cmd_absorb(struct repo *r, int argc, char **argv)
{
	static const char u[] = "absorb [--apply] [<range>]";
	struct strbuf out = STRBUF_INIT;
	const char *pos[1] = { NULL };
	struct absorb_hunk *v;
	bool apply = false;
	const struct opt opts[] = {
		{ "--apply", NULL, NULL, &apply },
		{ NULL, NULL, NULL, NULL },
	};
	int moved;
	size_t n;
	int rc;
	int np;

	np = parse_args(r, argc, argv, opts, pos, 1, u);

	if (np < 0)
		return -1;
	if (absorb_plan(r, pos[0], &v, &n))
		return -1;
	/* what moves where, and why the others stay */
	absorb_describe(r, v, n, &out);
	fputs(sb_str(&out), stdout);
	sb_release(&out);
	if (!apply) {
		if (n)
			printf("(a dry run: --apply moves them)\n");
		else
			printf("nothing to absorb\n");
		absorb_plan_free(v, n);
		return 0;
	}
	rc = absorb_apply_plan(r, pos[0], v, n, &moved);
	absorb_plan_free(v, n);
	if (rc >= 0)
		printf("absorbed %d change%s\n", moved, moved == 1 ? "" : "s");
	return rc ? -1 : 0;
}

int cmd_blame(struct repo *r, int argc, char **argv)
{
	static const char u[] = "blame [--cached] <path> [<sel>]";
	struct strbuf err = STRBUF_INIT, names = STRBUF_INIT;
	const char *pos[2] = { NULL, NULL };
	struct blame_count *v = NULL;
	struct fdiff *fd = NULL;
	bool cached = false;
	const struct opt opts[] = {
		{ "--cached", NULL, NULL, &cached },
		{ NULL, NULL, NULL, NULL },
	};
	char **ids = NULL;
	size_t n = 0, i;
	int rc = -1;
	char *path;
	int total;
	int np;

	np = parse_args(r, argc, argv, opts, pos, 2, u);

	if (np < 0)
		return -1;
	if (np < 1)
		return usage_err(r, u);
	path = path_arg(r, pos[0]);
	if (!path)
		return -1;
	if (load_diff(r, path, cached, &fd))
		goto out;
	if (!fd) {
		repo_err(r, "%s: no %schanges", path, cached ? "staged " : "");
		goto out;
	}
	if (pos[1] && sel_apply(fd, pos[1], &err) < 0) {
		repo_err(r, "%s", err.buf);
		goto out;
	}
	if (blame_change(r, fd, false, &v, &n, &total))
		goto out;
	ids = xcalloc(n + 1, sizeof(*ids));
	for (i = 0; i < n; i++)
		ids[i] = v[i].id;
	if (repo_log_commits(r, "%H %h %s", ids, n, &names))
		goto out;
	for (i = 0; i < n; i++) {
		const char *p = strstr(sb_str(&names), v[i].id);
		const char *s;

		s = p ? p + strlen(v[i].id) + 1 : v[i].id;

		printf("%d/%d %.*s\n", v[i].n, total, (int)strcspn(s, "\n"), s);
	}
	rc = 0;
out:
	free(ids);
	blame_counts_free(v, n);
	fdiff_free(fd);
	free(fd);
	free(path);
	sb_release(&err);
	sb_release(&names);
	return rc;
}

/*
 * 0 when done, 1 when stopped with a message in r->err, -1 on error. Both
 * of the last exit non-zero.
 */
static int series_result(struct repo *r, int rc, const char *done)
{
	if (rc == 0 && done)
		printf("%s\n", done);
	return rc ? -1 : 0;
}

int cmd_fixup(struct repo *r, int argc, char **argv)
{
	static const char u[] = "fixup <commit> | "
				"fixup --amend [-m <msg> | -F <file>] <commit>";
	struct fixup_opts o = { 0 };
	const struct opt opts[] = {
		{ "--amend", NULL, NULL, &o.amend },
		{ "--message", "-m", &o.message, NULL },
		{ "--file", "-F", &o.file, NULL },
		{ NULL, NULL, NULL, NULL },
	};
	const char *pos[1];
	int np;

	np = parse_args(r, argc, argv, opts, pos, 1, u);

	if (np < 0)
		return -1;
	if (np != 1 || (o.message && o.file) ||
	    ((o.message || o.file) && !o.amend))
		return usage_err(r, u);
	return series_result(r, fixup_commit(r, pos[0], &o),
			     o.amend ? "made an amend! commit" :
				       "made a fixup! commit");
}

int cmd_squash(struct repo *r, int argc, char **argv)
{
	static const char u[] = "squash [--dry-run] [<base>]";
	struct strbuf text = STRBUF_INIT;
	const char *pos[1] = { NULL };
	struct squash_plan p;
	bool dry = false;
	const struct opt opts[] = {
		{ "--dry-run", "-n", NULL, &dry },
		{ NULL, NULL, NULL, NULL },
	};
	int rc;
	int np;

	np = parse_args(r, argc, argv, opts, pos, 1, u);

	if (np < 0)
		return -1;
	if (squash_plan(r, np ? pos[0] : NULL, &p))
		return -1;
	/* each fixup and where it goes */
	squash_describe(&p, &text);
	fputs(sb_str(&text), stdout);
	if (dry) {
		squash_plan_release(&p);
		sb_release(&text);
		return 0;
	}
	rc = squash_run(r, &p);
	if (!rc) {
		sb_reset(&text);
		squash_summary(&p, &text);
		printf("%s\n", text.buf);
	}
	squash_plan_release(&p);
	sb_release(&text);
	return rc ? -1 : 0;
}

/*
 * squash-into: the commits into target, with target's message, both
 * messages (--squash) or msg.
 */
int cmd_squash_into(struct repo *r, int argc, char **argv)
{
	static const char u[] = "squash-into [--squash | -m <msg>] "
				"<target> <commit>...";
	const char *pos[65] = { NULL }, *msg = NULL;
	struct strbuf text = STRBUF_INIT;
	struct squash_plan p;
	bool both = false;
	const struct opt opts[] = {
		{ "--squash", NULL, NULL, &both },
		{ "--message", "-m", &msg, NULL },
		{ NULL, NULL, NULL, NULL },
	};
	int np, rc;

	np = parse_args(r, argc, argv, opts, pos, 65, u);
	if (np < 0)
		return -1;
	if (np < 2 || (both && msg))
		return usage_err(r, u);
	if (squash_into_plan(r, pos[0], pos + 1, (size_t)np - 1, msg, &p))
		return -1;
	if (both) {
		if (squash_into_message(r, &p, &text)) {
			squash_plan_release(&p);
			return -1;
		}
		squash_into_set_message(r, &p, sb_str(&text));
		sb_reset(&text);
	}
	rc = squash_run(r, &p);
	if (!rc) {
		squash_into_summary(&p, &text);
		printf("%s\n", text.buf);
	}
	squash_plan_release(&p);
	sb_release(&text);
	return rc ? -1 : 0;
}

int cmd_fixup_to(struct repo *r, int argc, char **argv)
{
	static const char u[] = "fixup-to <commit> <path> <sel> | "
				"fixup-to --cached <commit>";
	bool cached = false;
	const struct opt opts[] = {
		{ "--cached", NULL, NULL, &cached },
		{ NULL, NULL, NULL, NULL },
	};
	const char *pos[3];
	char *path;
	int rc;
	int np;

	np = parse_args(r, argc, argv, opts, pos, 3, u);

	if (np < 0)
		return -1;
	if (cached && np == 1)
		return series_result(r, fixup_to(r, pos[0], false),
				     "moved the staged changes");
	if (cached || np != 3)
		return usage_err(r, u);
	path = path_arg(r, pos[1]);
	if (!path)
		return -1;
	{
		const struct line_sel v = { path, pos[2], NULL };

		rc = fixup_to_lines(r, pos[0], &v, 1);
	}
	free(path);
	return series_result(r, rc, "moved the selection");
}

int cmd_defer(struct repo *r, int argc, char **argv)
{
	const char *after = NULL, *msg = NULL, *pos[3];
	const struct opt opts[] = {
		{ "--after", NULL, &after, NULL },
		{ "--message", "-m", &msg, NULL },
		{ NULL, NULL, NULL, NULL },
	};
	static const char u[] =
		"defer <commit> <path> <sel> [--after <commit>] [-m <msg>]";
	char *path;
	int rc;
	int np;

	np = parse_args(r, argc, argv, opts, pos, 3, u);

	if (np < 0)
		return -1;
	if (np != 3)
		return usage_err(r, u);
	path = path_arg(r, pos[1]);
	if (!path)
		return -1;
	rc = defer_lines(r, pos[0], path, pos[2], after, msg);
	free(path);
	return series_result(r, rc, "deferred the selection into a new commit");
}

int cmd_continue(struct repo *r, int argc, char **argv)
{
	struct split_state sp;
	bool keep = false;
	const struct opt opts[] = {
		{ "--keep", NULL, NULL, &keep },
		{ NULL, NULL, NULL, NULL },
	};
	int np;

	np = parse_args(r, argc, argv, opts, NULL, 0, "continue [--keep]");
	if (np < 0)
		return -1;
	/* --keep: the HEAD a check stopped at, of a split too */
	if (keep)
		return series_result(r, op_continue_keep(r), "done");
	split_state_load(r, &sp);
	if (sp.active) {
		split_state_release(&sp);
		return repo_err(r, "a split is in progress; finish it with "
				   "'git-carve-cli split --finish'");
	}
	return series_result(r, op_continue(r), "done");
}

int cmd_abort(struct repo *r, int argc, char **argv)
{
	struct split_state sp;
	bool force = false;
	const struct opt opts[] = {
		{ "--force", NULL, NULL, &force },
		{ NULL, NULL, NULL, NULL },
	};
	int rc, np = parse_args(r, argc, argv, opts, NULL, 0,
				"abort [--force]");

	if (np < 0)
		return -1;
	split_state_load(r, &sp);
	if (sp.active) {
		split_state_release(&sp);
		rc = split_abort(r, force);
		if (rc == 1) {
			printf("split forgotten; HEAD, index and work "
			       "tree are as they were\n");
			return 0;
		}
	} else {
		rc = op_abort(r);
	}
	if (!rc)
		printf("aborted\n");
	return rc;
}

/*
 * drop-commit and move-commit: the plan with --plan, else the rewrite.
 * onto NULL for a drop.
 */
static int reorder_cmd(struct repo *r, const char *id, const char *onto,
		       bool plan)
{
	struct strbuf text = STRBUF_INIT;
	struct reorder p;
	int rc;

	rc = reorder_plan(r, id, onto, &p);
	if (rc == 2) {
		printf("%s\n", sb_str(&r->err));
		sb_reset(&r->err);
		return 0;
	}
	if (rc)
		return -1;
	if (plan) {
		reorder_predict(r, &p);
		reorder_describe(&p, &text);
		fputs(text.buf, stdout);
	} else {
		rc = reorder_run(r, &p, &text);
		if (!rc)
			printf("%s\n", text.buf);
	}
	reorder_release(&p);
	sb_release(&text);
	return rc ? -1 : 0;
}

/* The arguments of drop-commit (n 1) and move-commit (n 2), usage u. */
static int reorder_args(struct repo *r, int argc, char **argv, int n,
			const char *u)
{
	const char *pos[2] = { NULL, NULL };
	bool plan = false;
	const struct opt opts[] = {
		{ "--plan", NULL, NULL, &plan },
		{ NULL, NULL, NULL, NULL },
	};
	int np;

	np = parse_args(r, argc, argv, opts, pos, n, u);
	if (np < 0)
		return -1;
	if (np != n)
		return usage_err(r, u);
	return reorder_cmd(r, pos[0], pos[1], plan);
}

/* drop-commit: the commit out of the series. */
int cmd_drop_commit(struct repo *r, int argc, char **argv)
{
	return reorder_args(r, argc, argv, 1, "drop-commit [--plan] <commit>");
}

/* move-commit: the commit on top of another of the series. */
int cmd_move_commit(struct repo *r, int argc, char **argv)
{
	return reorder_args(r, argc, argv, 2,
			    "move-commit [--plan] <commit> <onto>");
}
