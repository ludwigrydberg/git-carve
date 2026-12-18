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
	/* the version of git, from check_git_version_cached */
	int git_major, git_minor;
	/* absolute git rev-parse --git-path answers, fixed for the run */
	char **gpath_name, **gpath;
	size_t ngpath;
	/*
	 * In the TUI the undo entries of commands that change only the index
	 * wait and undo_flush writes them together.
	 */
	bool undo_defer;
	/*
	 * Set by an operation that failed without changing anything (a batch
	 * of lines), whose undo entry would record only what another git
	 * changed meanwhile: undo_run records none then.
	 */
	bool untouched;
	/*
	 * The operation since undo_begin wrote its undo entry or kept it
	 * back for undo_flush: what undo takes back next is new.
	 */
	bool recorded;
	/*
	 * Set by an operation that changed commits and refs, and of the
	 * index, the work tree and the tree of HEAD only what status_paths
	 * says (nothing when empty), so that a frontend asks the status of
	 * those paths alone (repo_status_paths).
	 */
	bool status_paths_set;
	struct argv status_paths;
	/* how often this process holds the lock of git carve (carvelock.h) */
	int lock_depth;
	int lock_taken; /* how often it was taken, nesting not counted */
	int lock_fd; /* the lock file while lock_depth, its fcntl lock held */
	/*
	 * HEAD, its branch and the index as a question before the operation
	 * showed them, or NULL: the next carve_lock refuses unless they are
	 * still that (repo_expect)
	 */
	char *expect_head, *expect_branch, *expect_index;
	/*
	 * What the operation since undo_begin does, in words for its undo
	 * entry in place of the caller's (the scope of a move), or empty
	 */
	struct strbuf undo_what;
	/*
	 * The undo entry of an operation from its transaction (change/txn.h):
	 * txn_expect the index's stamp when undo looked before it, txn_before
	 * the tree of the index the transaction started from, txn_after and
	 * txn_after_stamp the index it published. undo_tree is the tree undo
	 * found before any operation it records, of the index with the stamp
	 * undo_stamp.
	 */
	char *txn_expect, *txn_before, *txn_after, *txn_after_stamp;
	char *undo_tree, *undo_stamp;
	bool txn_done;
	/*
	 * With txn_keep set, the index before and after the transaction
	 * that published last, for txn_revert (change/txn.h).
	 */
	bool txn_keep, txn_had_index;
	struct strbuf txn_was, txn_made;
	/*
	 * The work-tree files the operation wrote, as it found them and as
	 * it left them, for its undo entry (ops/undo.h). A mode of 0 is no
	 * file.
	 */
	struct txn_file {
		char *path;
		struct strbuf was, made;
		unsigned was_mode, made_mode;
		bool ita; /* intent-to-add in the index it began from */
	} *txn_files;
	size_t txn_nfiles;
	/*
	 * The HEAD the operation made and the tree and stamp of the index it
	 * published, for its undo entry, or NULL
	 */
	char *op_head, *op_index, *op_stamp;
	/* the index tree the operation began from, when not undo's own */
	char *op_before;
	/* its end state could not be read: it records no undo entry */
	bool op_lost;
	/*
	 * The index image an operation checked (a staged diff's id), which
	 * it must still be when HEAD is amended with it (shared/commit.h).
	 */
	struct strbuf index_bound;
	bool index_bound_set;
	/* what undo.c keeps between commands */
	struct undo_cache *undo;
	/*
	 * The last patch apply_selection applied to the index, whether it was
	 * reversed (an unstage) or -U0, and the stamp of the index it applied
	 * to. The undo entry of a line stage can be this patch.
	 */
	struct strbuf last_patch;
	bool last_patch_reverse, last_patch_zero;
	char *last_patch_from;
	/* the last index entry asked for (ls-files -s), while the index stays */
	char *ie_stamp, *ie_path;
	struct strbuf ie_line;
	/* the cat-file processes of catfile.c, started when first asked */
	struct cat_workers *cf;
	/* the copy sources copies.c found, while HEAD stays */
	struct copy_cache *copies;
	/* the commits absorb.c listed, while the range and HEAD stay */
	struct absorb_cache *absorb;
	/* the commits of the series rebase.c listed, while HEAD stays */
	struct series_list *series;
	/*
	 * The index's tree while the index file is ix_tree_stamp. A status
	 * that saw nothing staged knows it, which spares undo a write-tree.
	 */
	char *ix_tree, *ix_tree_stamp;
	/* the renames rename.c found last, while they hold */
	struct rename_cache *renames;
	/* the counts of the split split.c found, while they hold */
	struct split_counts *split;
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
	void (*release[16])(struct repo *r);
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
 * The error to show after an operation failed: that git is gone when no
 * git is in PATH, since what failed then was only a symptom of that.
 */
const char *repo_err_text(const struct repo *r);
/*
 * rc, or after an operation that went well the error that git is gone
 * when no git is in PATH: what it found may rest on gits that did not
 * run (a ref that seemed missing). No process, a look at PATH.
 */
int repo_git_gone(struct repo *r, int rc);
/*
 * fn frees a module's cache in r when r is released. A module registers
 * it when it fills its cache, and once is enough.
 */
void repo_on_release(struct repo *r, void (*fn)(struct repo *r));
/* What the operation changed: status_paths, as n paths (none: NULL, 0). */
void repo_status_paths(struct repo *r, const char *const *paths, size_t n);
/*
 * Whether the repository has refs under dir_name ("refs/remotes",
 * "refs/tags"), usually without git.
 */
bool repo_has_refs(struct repo *r, const char *dir_name);
#define repo_has_remotes(r) repo_has_refs(r, "refs/remotes")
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

/*
 * Whether ref names oid now (NULL: whether it is gone), for a git that
 * failed after its work, as when it is killed right after it wrote the
 * ref. One git, with no error recorded.
 */
bool ref_is(struct repo *r, const char *ref, const char *oid);
/*
 * git update-ref -d ref, done when the ref is gone afterwards even if git
 * said it failed. quiet records no error, as after another one.
 */
int git_ref_delete(struct repo *r, const char *ref, bool quiet);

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
/* Forget what the last transaction left for undo (txn_*). */
void repo_txn_forget(struct repo *r);
/*
 * The index image an operation is bound to: what the caller's staging
 * published (txn_keep), or what a check of the staged diff saw
 * (index_bound), or NULL.
 */
const struct strbuf *repo_index_bound(const struct repo *r);
/* Forget the index the last transaction kept (txn_keep). */
void repo_txn_unkeep(struct repo *r);
/* The stamp repo_index_stamp gives for an index file of these bytes. */
char *index_stamp_of(const char *data, size_t len);
/* The index file of this worktree, or GIT_INDEX_FILE's. */
char *repo_index_path(struct repo *r);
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
