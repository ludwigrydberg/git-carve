// SPDX-License-Identifier: MIT
#include "cli/cli.h"
#include "ops/reorder.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "ops/gc.h"
#include "base/git.h"
#include "ops/undo.h"
#include "cli/args.h"
#include "cli/cmds/changes.h"
#include "cli/cmds/commits.h"
#include "cli/cmds/history.h"
#include "cli/cmds/trailers.h"
#include "ops/ops.h"

static const char usage_text[] =
	"usage: git-carve-cli <command> [<args>]\n"
	"\n"
	"Every operation of the git carve TUI as a command: the interface the\n"
	"tests drive. Not installed by default, not kept stable.\n"
	"\n"
	"<sel> names lines of the diff that 'git-carve-cli diff' shows: n258 (new\n"
	"side), o12 (old side), n250-260, o12,n12.\n"
	"\n"
	"Looking at changes\n"
	"   diff [--cached] <path>           annotated diff with old/new line numbers\n"
	"   show <commit> [<path>]           the same for a commit (no path: its files)\n"
	"   place (-w <path> | <commit> <path> [<line>])\n"
	"                                    where a line of a commit is in the\n"
	"                                    work tree (no line: the first changed,\n"
	"                                    -w: the work tree's first change)\n"
	"   renames                          staged and work-tree renames\n"
	"\n"
	"Staging\n"
	"   stage <path> <sel>               stage lines\n"
	"   unstage <path> <sel>             unstage lines (numbers from diff --cached)\n"
	"   stage-file <path>...             stage whole files\n"
	"   unstage-file <path>...           unstage whole files\n"
	"   set-staged <path> <sel> <file>   stage your own version of those lines\n"
	"   stage-move <from> <to>           stage only the move of a rename\n"
	"   unstage-move <from> <to>         unstage a rename, both halves\n"
	"\n"
	"Changing the work tree\n"
	"   discard <path> <sel>             throw unstaged lines away\n"
	"   discard-file <path>...           throw a file's unstaged changes away\n"
	"   substitute <path> <sel> s/a/b/   replace text in lines (--all: the file)\n"
	"   remove <path>...                 delete a file and stage the deletion\n"
	"   ignore <path>...                 never list an untracked file again\n"
	"   resolve --ours|--theirs <path>   take one side of a conflict\n"
	"\n"
	"Committing\n"
	"   commit [-m <msg>] [--amend] [-s] commit what is staged\n"
	"   commit --draft                   commit with the message being written\n"
	"   message [--set <file>|--clear|--template]\n"
	"                                    the message being written (TUI pane)\n"
	"   prefix                           the subsystem prefix for the staged files\n"
	"   undo [--list]                    undo the last change to index or HEAD\n"
	"\n"
	"Splitting and moving changes\n"
	"   split [<commit>]                 split HEAD or an older commit\n"
	"   split --finish|--abort|--status  the split in progress\n"
	"   fixup [--amend [-m <msg>]] <commit> a fixup! (amend!) commit of the staged\n"
	"                                    changes, for squash\n"
	"   signoff [<base>]                 your Signed-off-by on the commits without it\n"
	"   squash [--dry-run] [<base>]      squash the fixup!/amend! commits into theirs\n"
	"   squash-into [--squash | -m <msg>] <target> <commit>...\n"
	"                                    squash commits into an older one\n"
	"   trailer [-v <value>] (--draft <kind> | <kind> <commit>...)\n"
	"                                    a trailer on the message or commits\n"
	"   trailer-people [-n <count>] [<commit>...]\n"
	"                                    you, the authors and the trailers' people\n"
	"   trailer-tidy [--dry-run] (--draft | <commit>...)\n"
	"                                    the trailers in order, once each\n"
	"   fixup-to <commit> <path> <sel>   move unstaged lines into an older commit\n"
	"   defer <commit> <path> <sel>      move lines of a commit into a new one\n"
	"   move <commit> <path> [<sel>] --out|--into <c>|--new-after <c>|--new-before <c>\n"
	"                                    lines of any commit: out, into another, new\n"
	"   drop <commit> <path> [<sel>]     take lines out of a commit (and the files)\n"
	"   drop-commit [--plan] <commit>    take a whole commit out of the series\n"
	"   move-commit [--plan] <commit> <onto>\n"
	"                                    a whole commit on top of another one\n"
	"   edit <commit> <path> <sel> <file> the lines of a commit as file has them\n"
	"   reword <commit> [-m <msg>]       a new message for any commit\n"
	"   absorb [--apply] [<range>]       move each change to the commit it fixes\n"
	"   blame [--cached] <path> [<sel>]  the commits that last touched the lines\n"
	"   continue [--keep]                go on with the operation in progress\n"
	"   abort | status                   give it up, or show it\n"
	"\n"
	"Housekeeping\n"
	"   gc [--force]                     remove what git carve left behind\n"
	"   version                          the version of git-carve-cli\n";

void cli_usage(void)
{
	fputs(usage_text, stdout);
}

static int cmd_gc(struct repo *r, int argc, char **argv)
{
	struct strbuf out = STRBUF_INIT;
	bool force = false;
	const struct opt opts[] = {
		{ "--force", NULL, NULL, &force },
		{ NULL, NULL, NULL, NULL },
	};
	int rc;

	if (parse_args(r, argc, argv, opts, NULL, 0, "gc [--force]") < 0)
		return -1;
	rc = carve_gc(r, force, &out);
	fputs(sb_str(&out), stdout);
	sb_release(&out);
	return rc;
}

static int cmd_status(struct repo *r, int argc, char **argv)
{
	struct strbuf sb = STRBUF_INIT;

	if (parse_args(r, argc, argv, NULL, NULL, 0, "status") < 0)
		return -1;
	op_status_line(r, &sb);
	printf("%s\n", sb.len ? sb.buf : "nothing in progress");
	/* what the TUI offers to clean up and names at startup */
	if (gc_leftovers(r))
		printf("an interrupted operation left files behind: "
		       "git-carve-cli gc --force cleans them up\n");
	if (gc_snapshot_kept(r))
		printf("%s\n", SNAPSHOT_KEPT_MSG);
	sb_release(&sb);
	return 0;
}

static int cmd_version(struct repo *r, int argc, char **argv)
{
	printf("git-carve version %s\n", CARVE_VERSION);
	return 0;
}

static int cmd_undo(struct repo *r, int argc, char **argv)
{
	struct strbuf done = STRBUF_INIT, said = STRBUF_INIT;
	bool force = false, list = false;
	const struct opt opts[] = {
		{ "--force", NULL, NULL, &force },
		{ "--list", NULL, NULL, &list },
		{ NULL, NULL, NULL, NULL },
	};
	int np;

	np = parse_args(r, argc, argv, opts, NULL, 0,
			"undo [--force] | undo --list");

	if (np < 0)
		return -1;
	if (list) {
		struct undo_entry *v;
		size_t n, i;

		if (undo_list(r, &v, &n))
			return -1;
		for (i = n; i > 0; i--) {
			time_t t = (time_t)v[i - 1].time;
			char when[32];

			strftime(when, sizeof(when), "%Y-%m-%d %H:%M",
				 localtime(&t));
			printf("%-4d %s  %s%s%s\n", v[i - 1].seq, when,
			       v[i - 1].op, *v[i - 1].what ? " " : "",
			       v[i - 1].what);
		}
		undo_list_free(v, n);
		return 0;
	}
	if (undo_last(r, force, &done)) {
		sb_release(&done);
		return -1;
	}
	sb_adds(&said, "undid ");
	undo_words(sb_str(&done), &said);
	printf("%s\n", said.buf);
	sb_release(&said);
	sb_release(&done);
	return 0;
}

struct cmd {
	const char *name;
	int (*fn)(struct repo *r, int argc, char **argv);
	/*
	 * The paths among its arguments, for undo of a command that changes
	 * the work tree (undo_kind): f the first positional, a all of them,
	 * s the second (a commit comes first), c the files of the commit
	 * that is the first
	 */
	char files;
	enum op_id op; /* OPER_NONE for a command that changes nothing */
};

static const struct cmd cmds[] = {
	{ "abort", cmd_abort, 0, OPER_ABORT },
	{ "absorb", cmd_absorb, 0, OPER_ABSORB },
	{ "blame", cmd_blame, 0, OPER_NONE },
	{ "commit", cmd_commit, 0, OPER_COMMIT },
	{ "message", cmd_message, 0, OPER_NONE },
	{ "continue", cmd_continue, 0, OPER_CONTINUE },
	{ "defer", cmd_defer, 0, OPER_DEFER },
	{ "discard", cmd_discard, 'f', OPER_DISCARD },
	{ "discard-file", cmd_discard_file, 'a', OPER_DISCARD_FILE },
	{ "remove", cmd_remove, 'a', OPER_REMOVE },
	{ "ignore", cmd_ignore, 0, OPER_NONE },
	{ "diff", cmd_diff, 0, OPER_NONE },
	{ "fixup", cmd_fixup, 0, OPER_FIXUP },
	{ "fixup-to", cmd_fixup_to, 0, OPER_FIXUP_TO },
	{ "gc", cmd_gc, 0, OPER_NONE },
	{ "move", cmd_move, 0, OPER_MOVE },
	{ "drop", cmd_drop, 's', OPER_DROP },
	{ "drop-commit", cmd_drop_commit, 'c', OPER_DROP_COMMIT },
	{ "move-commit", cmd_move_commit, 0, OPER_MOVE_COMMIT },
	{ "reword", cmd_reword, 0, OPER_REWORD },
	{ "edit", cmd_edit, 0, OPER_EDIT },
	{ "place", cmd_place, 0, OPER_NONE },
	{ "prefix", cmd_prefix, 0, OPER_NONE },
	{ "renames", cmd_renames, 0, OPER_NONE },
	{ "resolve", cmd_resolve, 0, OPER_NONE },
	{ "set-staged", cmd_set_staged, 0, OPER_SET_STAGED },
	{ "show", cmd_show, 0, OPER_NONE },
	{ "split", cmd_split, 0, OPER_SPLIT },
	{ "signoff", cmd_signoff, 0, OPER_SIGNOFF },
	{ "squash", cmd_squash, 0, OPER_SQUASH },
	{ "squash-into", cmd_squash_into, 0, OPER_SQUASH_INTO },
	{ "trailer", cmd_trailer, 0, OPER_TRAILER },
	{ "trailer-people", cmd_trailer_people, 0, OPER_NONE },
	{ "trailer-tidy", cmd_trailer_tidy, 0, OPER_TRAILER_TIDY },
	{ "stage", cmd_stage, 0, OPER_STAGE },
	{ "stage-file", cmd_stage_file, 0, OPER_STAGE_FILE },
	{ "stage-move", cmd_stage_move, 0, OPER_STAGE_MOVE },
	{ "status", cmd_status, 0, OPER_NONE },
	{ "substitute", cmd_substitute, 'f', OPER_SUBSTITUTE },
	{ "undo", cmd_undo, 0, OPER_NONE },
	{ "unstage", cmd_unstage, 0, OPER_UNSTAGE },
	{ "unstage-file", cmd_unstage_file, 0, OPER_UNSTAGE_FILE },
	{ "unstage-move", cmd_unstage_move, 0, OPER_UNSTAGE_MOVE },
	{ "version", cmd_version, 0, OPER_NONE },
};

/* "stage f.c n3": the arguments, on one line and not too long. */
static void undo_what(int argc, char **argv, struct strbuf *out)
{
	int i;

	for (i = 1; i < argc && out->len < 80; i++) {
		const char *s;

		if (out->len)
			sb_addch(out, ' ');
		for (s = argv[i]; *s && out->len < 80; s++)
			sb_addch(out, *s == '\n' || *s == '\t' ? ' ' : *s);
	}
}

/*
 * The work-tree files a command may change, for undo, into paths. They
 * are its positional arguments, or only the first with 'f' in c->files,
 * relative to the top.
 */
static int undo_files(struct repo *r, const struct cmd *c, int argc,
		      char **argv, struct argv *paths)
{
	int i, k = 0;

	for (i = 1; i < argc; i++) {
		char *p;

		if (c->files == 'c' && !(argv[i][0] == '-' && argv[i][1]))
			return commit_paths(r, argv[i], paths);

		if (argv[i][0] == '-' && argv[i][1])
			continue;
		/*
		 * with 's', the second positional, since a commit comes
		 * first
		 */
		if (c->files == 's' && k++ != 1)
			continue;
		p = resolve_path(r, argv[i]);
		if (!p)
			return repo_err(r, OUTSIDE_MSG, argv[i]);
		argv_push(paths, p);
		free(p);
		if (c->files == 'f' || c->files == 's')
			break;
	}
	return 0;
}

/*
 * A mode of an undoable command that changes nothing, such as split
 * --status or drop-commit --plan.
 */
static bool read_only(const struct cmd *c, int argc, char **argv)
{
	int i;

	for (i = 1; i < argc; i++)
		if ((!strcmp(c->name, "split") &&
		     !strcmp(argv[i], "--status")) ||
		    (strstr(c->name, "-commit") && !strcmp(argv[i], "--plan")))
			return true;
	return false;
}

/* A command with its arguments, for undo_run. */
struct run {
	const struct cmd *c;
	int argc;
	char **argv;
};

static int run_fn(struct repo *r, void *arg)
{
	struct run *run = arg;

	return run->c->fn(r, run->argc, run->argv);
}

static int run_cmd_undoable(struct repo *r, const struct cmd *c, int argc,
			    char **argv)
{
	const struct op_info *op = &op_table[c->op];
	struct run run = { c, argc, argv };
	struct strbuf what = STRBUF_INIT;
	struct argv paths = ARGV_INIT;
	int rc;

	if (op->undo == UNDO_NONE || read_only(c, argc, argv))
		return c->fn(r, argc, argv);
	if (strcmp(op->name, c->name))
		die("%s: its operation is named %s", c->name, op->name);
	if ((op->undo == UNDO_WORKTREE) != !!c->files)
		die("%s: undo_kind and its paths disagree", c->name);
	if (c->files && undo_files(r, c, argc, argv, &paths)) {
		argv_clear(&paths);
		return -1;
	}
	undo_what(argc, argv, &what);
	rc = undo_run(r, c->op, (const char *const *)paths.v, paths.n,
		      sb_str(&what), run_fn, &run);
	argv_clear(&paths);
	sb_release(&what);
	return rc;
}

int cli_main(struct repo *r, int argc, char **argv)
{
	size_t i;

	for (i = 0; i < ARRAY_SIZE(cmds); i++)
		if (!strcmp(argv[0], cmds[i].name))
			return run_cmd_undoable(r, &cmds[i], argc, argv);
	repo_err(r, "unknown command '%s' (see 'git-carve-cli help')", argv[0]);
	return -1;
}
