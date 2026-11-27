// SPDX-License-Identifier: MIT
/* The commands that change lines and files in the index or the work tree. */
#include "change/batch.h"
#include "cli/cmds/changes.h"
#include "change/conflict.h"
#include "read/diff.h"
#include "base/git.h"
#include "change/index.h"
#include "change/patch.h"
#include "change/rename.h"
#include "ops/split.h"
#include "change/subst.h"
#include "ops/undo.h"
#include "shared/opstate.h"
#include "read/status.h"
#include "base/catfile.h"
#include "read/diffload.h"
#include "cli/args.h"
#include "change/copies.h"
#include "change/pathdiff.h"
#include "ops/worktree.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

int cmd_diff(struct repo *r, int argc, char **argv)
{
	static const char u[] = "diff [--cached] [-U<n>] [-W] [-w] <path>";
	struct strbuf out = STRBUF_INIT, note = STRBUF_INIT;
	struct diff_opts dopts = DIFF_OPTS_INIT;
	const char *unified = NULL;
	struct fdiff *fd = NULL;
	bool cached = false;
	const struct opt opts[] = {
		{ "--cached", NULL, NULL, &cached },
		{ "--staged", NULL, NULL, &cached },
		{ "--unified", "-U", &unified, NULL },
		{ "--function-context", "-W", NULL, &dopts.function_context },
		{ "--ignore-all-space", "-w", NULL, &dopts.ignore_ws },
		{ NULL, NULL, NULL, NULL },
	};
	const char *pos[1];
	char *path;
	int rc;
	int np;

	np = parse_args(r, argc, argv, opts, pos, 1, u);

	if (np < 0)
		return -1;
	if (np != 1)
		return usage_err(r, u);
	if (unified &&
	    (parse_int(unified, NULL, &dopts.context) || dopts.context < 0))
		return repo_err(r, "-U needs a number of lines, not '%s'",
				unified);
	path = path_arg(r, pos[0]);
	if (!path)
		return -1;
	rc = load_path_diff(r, path, cached, &dopts, &fd, &note);
	if (!rc && note.len)
		printf("# %s\n", note.buf);
	if (!rc && fd) {
		diff_annotate(fd, &out);
		fwrite(out.buf, 1, out.len, stdout);
	}
	fdiff_free(fd);
	free(fd);
	free(path);
	sb_release(&note);
	sb_release(&out);
	return rc;
}

static int cmd_stage_common(struct repo *r, int argc, char **argv,
			    enum patch_dir dir)
{
	const char *u = dir == PATCH_STAGE ? "stage <path> <sel>" :
					     "unstage <path> <sel>";
	const char *pos[2];
	char *path;
	int rc, np = parse_args(r, argc, argv, NULL, pos, 2, u);

	if (np < 0)
		return -1;
	if (np != 2)
		return usage_err(r, u);
	path = path_arg(r, pos[0]);
	if (!path)
		return -1;
	{
		/* in a transaction, as for an editor (change/txn.h) */
		struct line_sel one = { path, pos[1], NULL };

		rc = stage_batch(r, &one, 1, dir);
	}
	free(path);
	return rc;
}

int cmd_stage(struct repo *r, int argc, char **argv)
{
	return cmd_stage_common(r, argc, argv, PATCH_STAGE);
}

int cmd_unstage(struct repo *r, int argc, char **argv)
{
	return cmd_stage_common(r, argc, argv, PATCH_UNSTAGE);
}

static int cmd_file_common(struct repo *r, int argc, char **argv, bool stage)
{
	const char *u = stage ? "stage-file <path>..." :
				"unstage-file <path>...";
	const char **pos = xcalloc((size_t)argc + 1, sizeof(*pos));
	char **paths;
	int i, rc = 0, np = parse_args(r, argc, argv, NULL, pos, argc, u);

	if (np == 0)
		rc = usage_err(r, u);
	if (np <= 0)
		rc = -1;
	paths = xcalloc((size_t)(np > 0 ? np : 0) + 1, sizeof(*paths));
	for (i = 0; i < np && !rc; i++) {
		paths[i] = path_arg(r, pos[i]);
		if (!paths[i])
			rc = -1;
	}
	/* all the paths in one git */
	if (!rc && np > 0)
		rc = stage ? stage_files(r, (const char *const *)paths,
					 (size_t)np) :
			     unstage_files(r, (const char *const *)paths,
					   (size_t)np);
	for (i = 0; i < np; i++)
		free(paths[i]);
	free(paths);
	free(pos);
	return rc;
}

int cmd_stage_file(struct repo *r, int argc, char **argv)
{
	return cmd_file_common(r, argc, argv, true);
}

int cmd_unstage_file(struct repo *r, int argc, char **argv)
{
	return cmd_file_common(r, argc, argv, false);
}

int cmd_substitute(struct repo *r, int argc, char **argv)
{
	static const char u[] =
		"substitute <path> <sel> s/<pattern>/<replacement>/[gi] | "
		"substitute --all <path> s/<pattern>/<replacement>/[gi]";
	const char *pos[3];
	bool all = false;
	const struct opt opts[] = {
		{ "--all", NULL, NULL, &all },
		{ NULL, NULL, NULL, NULL },
	};
	int changed;
	char *path;
	int np;

	np = parse_args(r, argc, argv, opts, pos, 3, u);

	if (np < 0)
		return -1;
	if (np != (all ? 2 : 3))
		return usage_err(r, u);
	path = path_arg(r, pos[0]);
	if (!path)
		return -1;
	changed = worktree_substitute(r, path, all ? NULL : pos[1], pos[np - 1],
				      NULL);
	if (changed > 0)
		printf("%d line%s changed\n", changed, changed == 1 ? "" : "s");
	free(path);
	return changed < 0 ? -1 : 0;
}

int cmd_discard(struct repo *r, int argc, char **argv)
{
	static const char u[] = "discard <path> <sel>";
	const char *pos[2];
	char *path;
	int rc;
	int np;

	np = parse_args(r, argc, argv, NULL, pos, 2, u);

	if (np < 0)
		return -1;
	if (np != 2)
		return usage_err(r, u);
	path = path_arg(r, pos[0]);
	if (!path)
		return -1;
	{
		/* checked and put back as a batch is (worktree.h) */
		struct line_sel one = { path, pos[1], NULL };

		rc = worktree_discard_batch(r, &one, 1);
	}
	free(path);
	return rc;
}

int cmd_remove(struct repo *r, int argc, char **argv)
{
	const char **pos = xcalloc((size_t)argc + 1, sizeof(*pos));
	static const char u[] = "remove <path>...";
	int rc = 0;
	int np;
	int i;

	np = parse_args(r, argc, argv, NULL, pos, argc, u);

	if (np == 0)
		rc = usage_err(r, u);
	if (np <= 0)
		rc = -1;
	for (i = 0; i < np && !rc; i++) {
		char *path = path_arg(r, pos[i]);

		if (!path) {
			rc = -1;
			break;
		}
		rc = worktree_remove(r, path);
		free(path);
	}
	free(pos);
	return rc;
}

int cmd_ignore(struct repo *r, int argc, char **argv)
{
	const char **pos = xcalloc((size_t)argc + 1, sizeof(*pos));
	static const char u[] = "ignore <path>...";
	int rc = 0;
	int np;
	int i;

	np = parse_args(r, argc, argv, NULL, pos, argc, u);

	if (np == 0)
		rc = usage_err(r, u);
	if (np <= 0)
		rc = -1;
	for (i = 0; i < np && !rc; i++) {
		char *path = path_arg(r, pos[i]);

		if (!path) {
			rc = -1;
			break;
		}
		rc = exclude_untracked(r, path);
		free(path);
	}
	free(pos);
	return rc;
}

int cmd_discard_file(struct repo *r, int argc, char **argv)
{
	const char **pos = xcalloc((size_t)argc + 1, sizeof(*pos));
	static const char u[] = "discard-file <path>...";
	int rc = 0;
	int np;
	int i;

	np = parse_args(r, argc, argv, NULL, pos, argc, u);

	if (np == 0)
		rc = usage_err(r, u);
	if (np <= 0)
		rc = -1;
	{
		/* all files or none */
		struct line_sel *v = xcalloc((size_t)np + 1, sizeof(*v));
		char **paths = xcalloc((size_t)np + 1, sizeof(*paths));

		for (i = 0; i < np && !rc; i++) {
			paths[i] = path_arg(r, pos[i]);
			if (!paths[i])
				rc = -1;
			v[i] = (struct line_sel){ paths[i], "", NULL };
		}
		if (!rc && np > 0)
			rc = worktree_discard_batch(r, v, (size_t)np);
		for (i = 0; i < np; i++)
			free(paths[i]);
		free(paths);
		free(v);
	}
	free(pos);
	return rc;
}

int cmd_resolve(struct repo *r, int argc, char **argv)
{
	static const char u[] = "resolve --ours | --theirs <path> [<n>]";
	bool ours = false, theirs = false;
	const struct opt opts[] = {
		{ "--ours", NULL, NULL, &ours },
		{ "--theirs", NULL, NULL, &theirs },
		{ NULL, NULL, NULL, NULL },
	};
	const char *pos[2];
	char *path;
	int n = 0;
	int rc;
	int np;

	np = parse_args(r, argc, argv, opts, pos, 2, u);

	if (np < 0)
		return -1;
	if (np < 1 || ours == theirs)
		return usage_err(r, u);
	if (np == 2 && (parse_int(pos[1], NULL, &n) || n < 1))
		return repo_err(r, "'%s': conflicts are numbered from 1",
				pos[1]);
	path = path_arg(r, pos[0]);
	if (!path)
		return -1;
	rc = worktree_resolve(r, path, n, theirs);
	free(path);
	return rc;
}

int cmd_renames(struct repo *r, int argc, char **argv)
{
	struct file_status *fs = NULL;
	struct rename *v = NULL;
	size_t n = 0, nv = 0, i;
	int rc;

	if (parse_args(r, argc, argv, NULL, NULL, 0, "renames") < 0)
		return -1;
	if (load_status(r, &fs, &n))
		return -1;
	rc = find_renames(r, fs, n, &v, &nv);
	for (i = 0; !rc && i < nv; i++)
		printf("R%03d %s -> %s (%s)\n", v[i].score, v[i].from, v[i].to,
		       v[i].staged ? "staged" : "in the work tree");
	free_renames(v, nv);
	free_status(fs, n);
	return rc;
}

static int cmd_move_common(struct repo *r, int argc, char **argv, bool stage)
{
	const char *u = stage ? "stage-move <from> <to>" :
				"unstage-move <from> <to>";
	const char *pos[2];
	char *from, *to;
	int rc = -1, np = parse_args(r, argc, argv, NULL, pos, 2, u);

	if (np < 0)
		return -1;
	if (np != 2)
		return usage_err(r, u);
	from = path_arg(r, pos[0]);
	to = from ? path_arg(r, pos[1]) : NULL;
	if (to)
		rc = stage ? stage_move(r, from, to) :
			     unstage_move(r, from, to);
	free(from);
	free(to);
	return rc;
}

int cmd_stage_move(struct repo *r, int argc, char **argv)
{
	return cmd_move_common(r, argc, argv, true);
}

int cmd_unstage_move(struct repo *r, int argc, char **argv)
{
	return cmd_move_common(r, argc, argv, false);
}

int cmd_set_staged(struct repo *r, int argc, char **argv)
{
	struct strbuf content = STRBUF_INIT, show = STRBUF_INIT;
	bool cached = false, print = false;
	const struct opt opts[] = {
		{ "--cached", NULL, NULL, &cached },
		{ "--print", NULL, NULL, &print },
		{ NULL, NULL, NULL, NULL },
	};
	static const char u[] =
		"set-staged [--cached] [--print] <path> <sel> [<file>]";
	const char *pos[3];
	char *path;
	int rc;
	int np;

	np = parse_args(r, argc, argv, opts, pos, 3, u);

	if (np < 0)
		return -1;
	if (np != (print ? 2 : 3))
		return usage_err(r, u);
	if (!print) {
		const char *f = pos[2];

		if (read_file(strcmp(f, "-") ? f : "/dev/stdin", &content)) {
			sb_release(&content);
			return repo_err(r, "cannot read %s", f);
		}
	}
	path = path_arg(r, pos[0]);
	if (!path) {
		sb_release(&content);
		return -1;
	}
	rc = set_staged(r, path, pos[1], cached,
			print ? NULL : sb_str(&content), content.len, &show);
	if (!rc && print)
		fwrite(sb_str(&show), 1, show.len, stdout);
	free(path);
	sb_release(&content);
	sb_release(&show);
	return rc;
}
