// SPDX-License-Identifier: MIT
/* The commands that make commits, split one and show one. */
#include "cli/cmds/commits.h"
#include "read/linemap.h"
#include "read/diff.h"
#include "base/git.h"
#include "ops/split.h"
#include "shared/message.h"
#include "shared/rebase.h"
#include "shared/cdiff.h"
#include "base/revs.h"
#include "cli/args.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

int cmd_prefix(struct repo *r, int argc, char **argv)
{
	char *p;

	if (parse_args(r, argc, argv, NULL, NULL, 0, "prefix") < 0)
		return -1;
	p = suggest_prefix(r);
	if (!p)
		return repo_err(r,
				"no prefix to suggest (nothing staged, or "
				"no prefixes in the history of these files)");
	printf("%s: \n", p);
	free(p);
	return 0;
}

int cmd_message(struct repo *r, int argc, char **argv)
{
	static const char u[] = "message [--set <file> | --clear | --template]";
	bool clear = false, tmpl = false;
	struct strbuf t = STRBUF_INIT;
	const char *set = NULL;
	const struct opt opts[] = {
		{ "--set", NULL, &set, NULL },
		{ "--clear", NULL, NULL, &clear },
		{ "--template", NULL, NULL, &tmpl },
		{ NULL, NULL, NULL, NULL },
	};
	int np, rc = 0;
	char cc;

	np = parse_args(r, argc, argv, opts, NULL, 0, u);
	if (np < 0)
		return -1;
	if (!!set + clear + tmpl > 1)
		return usage_err(r, u);
	if (clear) {
		draft_remove(r);
	} else if (tmpl) {
		rc = commit_template(r, config_signoff(r), &t, &cc);
		fputs(sb_str(&t), stdout);
	} else if (set) {
		rc = read_file(strcmp(set, "-") ? set : "/dev/stdin", &t) ?
			     repo_err(r, "cannot read %s", set) :
			     draft_write(r, t.buf, t.len);
	} else {
		rc = draft_read(r, &t);
		fputs(sb_str(&t), stdout);
	}
	sb_release(&t);
	return rc;
}

int cmd_commit(struct repo *r, int argc, char **argv)
{
	static const char u[] = "commit [-m <msg> | -F <file> | --draft] "
				"[--amend] [-s | --no-signoff]";
	bool signoff = false, no_signoff = false, draft = false;
	struct commit_opts o = { 0 };
	const struct opt opts[] = {
		{ "--message", "-m", &o.message, NULL },
		{ "--file", "-F", &o.file, NULL },
		{ "--amend", NULL, NULL, &o.amend },
		{ "--signoff", "-s", NULL, &signoff },
		{ "--no-signoff", NULL, NULL, &no_signoff },
		{ "--draft", NULL, NULL, &draft },
		{ NULL, NULL, NULL, NULL },
	};
	int np;

	np = parse_args(r, argc, argv, opts, NULL, 0, u);

	if (np < 0)
		return -1;
	if ((o.message && o.file) || (signoff && no_signoff) ||
	    (draft && (o.message || o.file || o.amend)))
		return usage_err(r, u);
	o.signoff = signoff || (!no_signoff && config_signoff(r));
	return draft ? commit_draft(r, &o) : carve_commit(r, &o);
}

/* "  <short> <subject>" for each commit of ids, in one git log. */
static int print_commits(struct repo *r, const struct strbuf *ids)
{
	const char *pos = sb_str(ids), *end = pos + ids->len, *l;
	struct strbuf out = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	size_t len;

	while ((l = next_line(&pos, end, &len))) {
		char *id = xstrndup(l, len);

		argv_push(&a, id);
		free(id);
	}
	if (!repo_log_commits(r, "  %h %s", a.v, a.n, &out))
		fputs(sb_str(&out), stdout);
	argv_clear(&a);
	sb_release(&out);
	return 0;
}

int cmd_split(struct repo *r, int argc, char **argv)
{
	bool finish = false, abrt = false, force = false, status = false;
	const struct opt opts[] = {
		{ "--finish", NULL, NULL, &finish },
		{ "--abort", NULL, NULL, &abrt },
		{ "--force", NULL, NULL, &force },
		{ "--status", NULL, NULL, &status },
		{ NULL, NULL, NULL, NULL },
	};
	struct strbuf sb = STRBUF_INIT;
	static const char u[] =
		"split [<commit>] | --finish | --abort [--force] | --status";
	struct split_state st;
	const char *pos[1];
	int rc;
	int np;

	np = parse_args(r, argc, argv, opts, pos, 1, u);

	if (np < 0)
		return -1;
	if (finish + abrt + status > 1 || (force && !abrt) ||
	    (np && (finish || abrt || status)))
		return usage_err(r, u);
	if (status) {
		split_state_load(r, &st);
		if (!st.active) {
			printf("no split in progress\n");
		} else {
			split_status_line(&st, &sb);
			printf("%s\n", sb.buf);
		}
		split_state_release(&st);
		sb_release(&sb);
		return 0;
	}
	if (finish) {
		rc = split_finish(r, &sb);
		if (!rc) {
			int n = (int)count_lines(sb.buf, sb.len);

			printf("split finished: %d commit%s\n", n,
			       n == 1 ? "" : "s");
			print_commits(r, &sb);
			if (foreign_rebase(r))
				printf("your rebase is still in progress: "
				       "git rebase --continue goes on\n");
		}
		sb_release(&sb);
		return rc;
	}
	if (abrt) {
		rc = split_abort(r, force);
		if (rc == 1)
			printf("split forgotten; HEAD, index and work tree "
			       "are as they were\n");
		else if (!rc)
			printf("split aborted; HEAD is the original commit "
			       "again\n");
		return rc > 0 ? 0 : rc;
	}
	rc = split_start(r, np ? pos[0] : NULL);
	if (rc)
		return rc;
	split_state_load(r, &st);
	fprintf(stderr, "%s", sb_str(&r->warn));
	sb_reset(&r->warn);
	printf("splitting %.7s \"%s\": its changes are now unstaged.\n"
	       "Stage and commit them piece by piece (git-carve-cli commit), "
	       "then run\n'git-carve-cli split --finish'.\n",
	       st.orig, st.subject);
	if (st.in_rebase)
		printf("(In your rebase: continue it after the finish.)\n");
	split_state_release(&st);
	return 0;
}

/*
 * place: where line (the first the commit changes without one) of path in
 * commit is in the work tree, as E opens it. -w: the first line the work
 * tree changes in path.
 */
int cmd_place(struct repo *r, int argc, char **argv)
{
	static const char u[] = "place (-w <path> | <commit> <path> [<line>])";
	struct strbuf note = STRBUF_INIT;
	const char *pos[3], *wt = NULL;
	struct fdiff *fd = NULL;
	const struct opt opts[] = {
		{ "--worktree", "-w", &wt, NULL },
		{ NULL, NULL, NULL, NULL },
	};
	int np, line = 0, rc;
	struct wt_place p;
	char *path;

	np = parse_args(r, argc, argv, opts, pos, 3, u);
	if (np < 0)
		return -1;
	if (wt && np)
		return usage_err(r, u);
	if (wt) {
		path = path_arg(r, wt);
		rc = path ? worktree_first_line(r, path, &line) : -1;
		if (!rc)
			printf("%s:%d\n", path, line);
		free(path);
		return rc ? -1 : 0;
	}
	if (np < 2 || (np == 3 && (parse_int(pos[2], NULL, &line) || line < 1)))
		return usage_err(r, u);
	path = path_arg(r, pos[1]);
	if (!path)
		return -1;
	rc = line ? 0 :
		    load_commit_path_diff(r, pos[0], path, NULL, &fd, &note);
	if (!rc && !line)
		line = fdiff_first_line(fd);
	if (!rc)
		rc = worktree_place(r, pos[0], path, line, &p);
	if (!rc) {
		printf("%s:%d\n", p.path, p.line);
		if (p.moved)
			printf("%s\n", PLACE_MOVED_MSG);
		free(p.path);
	}
	fdiff_free(fd);
	free(fd);
	free(path);
	sb_release(&note);
	return rc ? -1 : 0;
}

int cmd_show(struct repo *r, int argc, char **argv)
{
	struct strbuf out = STRBUF_INIT, note = STRBUF_INIT;
	static const char u[] = "show <commit> [<path>]";
	struct fdiff *fd = NULL;
	const char *pos[2];
	char *path;
	int rc;
	int np;

	np = parse_args(r, argc, argv, NULL, pos, 2, u);

	if (np < 0)
		return -1;
	if (np == 1) {
		/* the files the commit changes, as the Commit section lists them */
		struct cfile *f;
		size_t n, i;

		if (commit_files(r, pos[0], &f, &n))
			return -1;
		for (i = 0; i < n; i++)
			if (f[i].from)
				printf("%c\t%s\t%s\n", f[i].status, f[i].from,
				       f[i].path);
			else
				printf("%c\t%s\n", f[i].status, f[i].path);
		cfiles_free(f, n);
		return 0;
	}
	if (np != 2)
		return usage_err(r, u);
	path = path_arg(r, pos[1]);
	if (!path)
		return -1;
	rc = load_commit_path_diff(r, pos[0], path, NULL, &fd, &note);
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
