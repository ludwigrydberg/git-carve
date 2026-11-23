/* SPDX-License-Identifier: MIT */
#ifndef CARVE_GIT_H
#define CARVE_GIT_H

#include "base/util.h"

/*
 * The repository context every core function gets. There is no global
 * state. Errors and warnings are collected here, and the CLI prints them
 * while the TUI shows them in its status line.
 */
struct undo_queued;

struct repo {
	char *top;	  /* absolute work tree top level */
	char *prefix;	  /* cwd relative to toplevel, "" or "dir/" */
	char *carve_dir;  /* $GIT_DIR/carve (per worktree) */
	char *empty_tree; /* computed when first needed */
	/* absolute git rev-parse --git-path answers, fixed for the run */
	char **gpath_name, **gpath;
	size_t ngpath;
	/* the index file's stamp and its tree, as undo last saw them */
	char *undo_stamp, *undo_index;
	/*
	 * In the TUI the undo entries of commands that change only the index
	 * wait here and undo_flush writes them together. undo_quiet says no
	 * operation was in progress when the history was last read.
	 */
	bool undo_defer, undo_quiet;
	/* the undo refs as listed by undo_begin, for its undo_end */
	struct strbuf undo_refs;
	bool undo_refs_valid;
	/*
	 * The last patch apply_selection applied to the index, whether it was
	 * reversed (an unstage) or -U0, and the stamp of the index it applied
	 * to. The undo entry of a line stage can be this patch.
	 */
	struct strbuf last_patch;
	bool last_patch_reverse, last_patch_zero;
	char *last_patch_from;
	struct undo_queued *undo_q;
	size_t undo_nq, undo_aq;
	/* the last index entry asked for (ls-files -s), while the index stays */
	char *ie_stamp, *ie_path;
	struct strbuf ie_line;
	/* the cat-file processes of catfile.c, started when first asked */
	struct cat_workers *cf;
	/* HEAD's blobs sorted by id, for copy_source, while HEAD is hb_tree */
	struct head_blob {
		char *oid, *path;
	} *hb;
	size_t nhb;
	char *hb_tree;
	/*
	 * Blobs that git did not have while HEAD's tree was nc_tree. They are
	 * no copy, even after git add has written them.
	 */
	char **nc;
	size_t nnc;
	char *nc_tree;
	/* the commits absorb listed for ab_key, "<range> <HEAD>" */
	char *ab_key;
	struct strbuf ab_list;
	/*
	 * The commits above sl_id up to sl_head that check_series_commit
	 * listed (git rev-list --parents --boundary), for list_commits
	 */
	char *sl_id, *sl_head;
	struct strbuf sl;
	/*
	 * The index's tree while the index file is ix_tree_stamp. A status
	 * that saw nothing staged knows it, which spares undo a write-tree.
	 */
	char *ix_tree, *ix_tree_stamp;
	/* the last answer of find_renames and the key it was for */
	char *rn_key;
	struct rename *rn;
	size_t nrn;
	/* the counts split_state_load found, and the key they hold for */
	char *split_key;
	int split_made, split_added, split_removed;
	/*
	 * Set by the TUI for a split of a huge commit. Its status then counts
	 * the files left instead of the lines, because --numstat reads every
	 * blob, which takes 2.8 s on a kernel release.
	 */
	bool split_big;
	/* the configuration config.c read, when first asked */
	struct config_cache *cfg;
	struct strbuf err; /* last error, one line */
	/*
	 * What git printed behind the error, such as a hook's output. The
	 * TUI shows it. The CLI has already shown it as it came.
	 */
	struct strbuf err_detail;
	struct strbuf warn; /* accumulated warnings, one per line */
	/* how modules that keep caches here free them (repo_on_release) */
	void (*release[8])(struct repo *r);
	size_t nrelease;
	/* gits started early for the first screen (repo_prefetch) */
	struct prefetch *pre;
	size_t npre;
	bool tty; /* may run interactive children (editor) */
};

/* Options that make git's path output parseable whatever the config. */
#define GIT_PLAIN "-c", "core.quotePath=false"
/*
 * An editor that accepts the message it is given, for commits and
 * rebases that git-carve drives itself.
 */
#define GIT_EDITOR_QUIET "GIT_EDITOR=true"
extern const char *const git_quiet_editor[]; /* { GIT_EDITOR_QUIET } */
/* More paths than this go to git on stdin (--pathspec-from-file). */
#define PATHSPEC_ARGS_MAX 64

int repo_err(struct repo *r, const char *fmt, ...) PRINTF_LIKE(2, 3);
/*
 * fn frees a module's cache in r when r is released. A module registers
 * it when it fills its cache, and once is enough.
 */
void repo_on_release(struct repo *r, void (*fn)(struct repo *r));
/* Whether the repository has remote-tracking branches, usually without git. */
bool repo_has_remotes(struct repo *r);
/* After repo_err(), keep what git printed as the error's detail. */
void repo_err_detail(struct repo *r, const struct strbuf *out);
void repo_warn(struct repo *r, const char *fmt, ...) PRINTF_LIKE(2, 3);

/* Locate the repository, chdir to its toplevel and fill *r. */
int repo_open(struct repo *r);
void repo_release(struct repo *r);

/*
 * Run "git <args...>" and capture stdout. When git fails, its first line
 * on stderr goes to r->err.
 */
int git_out(struct repo *r, struct strbuf *out, ...) SENTINEL;
/*
 * run_git with no input. A prefetched git with the same arguments
 * answers it if there is one.
 */
int git_argv(struct repo *r, const struct argv *args, struct strbuf *out,
	     struct strbuf *errb);
/* git_out without the output. */
int git_quiet(struct repo *r, ...) SENTINEL;
/* The exit status only, with no error recorded. */
int git_status_of(struct repo *r, ...) SENTINEL;
/* git_out with extra "K=V" environment entries, ended by NULL. */
int git_env(struct repo *r, const char *const *env, struct strbuf *out,
	    ...) SENTINEL;
/* git_out with data on stdin. */
int git_in(struct repo *r, const char *in, size_t inlen, struct strbuf *out,
	   ...) SENTINEL;
/* The first line git prints, as a new string, or NULL. */
char *git_line(struct repo *r, ...) SENTINEL;

/* Set r->err from a failed command's stderr. */
int git_fail(struct repo *r, const char *what, const struct strbuf *errb);

/* The start of every git diff we parse, immune to the user's config. */
void push_diff_args(struct argv *a);

/* The path of a file in r->carve_dir. */
char *carve_path(struct repo *r, const char *name);

/*
 * Start git args in the background now, for a question asked soon with
 * the same arguments. The first git_out or git_argv asking it takes its
 * output. One that failed runs again when its error is shown.
 * repo_prefetch_drop stops the ones nobody asked.
 */
void repo_prefetch(struct repo *r, const struct argv *args);
void repo_prefetch_drop(struct repo *r);

/*
 * The absolute path of name in $GIT_DIR (git rev-parse --git-path), asked
 * once per repo, or NULL if git fails.
 */
const char *repo_git_path(struct repo *r, const char *name);
/* repo_git_path as a copy. */
char *repo_git_path_dup(struct repo *r, const char *name);
/*
 * The index file's checksum and size as "<hex>-<size>", read from its
 * last 20 bytes without git. It changes whenever the index does. NULL
 * when there is none to trust, with no index or with index.skipHash.
 */
char *repo_index_stamp(struct repo *r);
/* The index file of this worktree, or GIT_INDEX_FILE's. */
char *repo_index_path(struct repo *r);
/*
 * git ls-files -s for path, added to line if not NULL. Returns 1 when
 * path is in the index, 0 when not, -1 on error. git is asked again only
 * when the index file changed or for another path.
 */
int index_entry_of(struct repo *r, const char *path, struct strbuf *line);
/*
 * The branch HEAD is on ("main" for refs/heads/main), read from the HEAD
 * file without git, or NULL when HEAD is detached. *known is false when
 * the file says something else, such as another symref or a reftable
 * placeholder, or cannot be read. Ask git then.
 */
char *repo_head_branch(struct repo *r, bool *known);
/* Whether name exists in $GIT_DIR. */
bool git_path_exists(struct repo *r, const char *name);

/* git apply that keeps whitespace as it is, whatever the config. */
#define GIT_APPLY_PLAIN "-c", "apply.ignoreWhitespace=no"

#endif
