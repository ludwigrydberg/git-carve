// SPDX-License-Identifier: MIT
/*
 * Undo entries and reverting them (see undo.h). Recording and reverting
 * share how a state is captured and how the entries are listed, and they
 * stay one module for it.
 */
#include "base/carvelock.h"
#include "shared/publish.h"
#include "base/indexfile.h"
#include "change/cachetree.h"
#include "change/snapshot.h"
#include "ops/undo.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void undo_queue_free(struct repo *r);

/*
 * What undo keeps between commands. The index file's stamp and its tree
 * as undo last saw them. quiet says no operation was in progress when the
 * history was last read. The undo refs as undo_begin listed them, for its
 * undo_end. The queued entries undo_flush writes together. The index file
 * as it was when the command began, whose tree undo_begin found, for the
 * tree after the command (index_file_tree).
 */
struct undo_cache {
	char *stamp, *index;
	bool quiet;
	struct strbuf refs;
	bool refs_valid;
	int refs_lock; /* the take of the lock that read refs */
	struct undo_queued *q;
	size_t nq, aq;
	struct index_copy was;
};

static void uc_release(struct repo *r)
{
	struct undo_cache *c = r->undo;

	if (!c)
		return;
	undo_queue_free(r);
	free(c->stamp);
	free(c->index);
	sb_release(&c->refs);
	index_copy_release(&c->was);
	free(c);
	r->undo = NULL;
}

static struct undo_cache *uc(struct repo *r)
{
	if (!r->undo) {
		r->undo = xcalloc(1, sizeof(*r->undo));
		repo_on_release(r, uc_release);
	}
	return r->undo;
}

#include "shared/opstate.h"
#include "change/patch.h"
#include "base/spawn.h"
#include "base/config.h"
#include "base/catfile.h"
#include "base/testpoint.h"
#include "base/revs.h"
#include "shared/message.h"
#include "change/txn.h"

/* the files of a command could not be saved, so it did not run */
#define SAVE_FAILED_MSG "cannot save %s for undo; nothing changed"

#define HEAD_MOVED_MSG \
	"HEAD has moved since '%s' (use --force to undo it anyway)"

/* undo entries are git-carve's own bookkeeping, not the user's commits */
static const char *const undo_ident[] = {
	"GIT_AUTHOR_NAME=git-carve",
	"GIT_AUTHOR_EMAIL=git-carve@localhost",
	"GIT_COMMITTER_NAME=git-carve",
	"GIT_COMMITTER_EMAIL=git-carve@localhost",
	NULL,
};

/*
 * The state, with head as HEAD if given, and before the state at the start
 * of the command when there is one, for index_file_tree. A failed write-tree
 * leaves its reason in r->err when report is set.
 */
static int capture_head(struct repo *r, struct undo_state *st, bool report,
			const char *head, const struct undo_state *before)
{
	struct strbuf out = STRBUF_INIT, keep = STRBUF_INIT;
	int tries, rc = -1;

	if (head) {
		st->head = xstrdup(head);
	} else {
		char *h = repo_rev(r, "HEAD");

		st->head = h ? h : xstrdup("-");
	}
	if ((r->ix_tree && r->ix_tree_stamp) ||
	    (r->undo_tree && r->undo_stamp)) {
		char *now = repo_index_stamp(r);
		const char *tree = NULL;

		/* the index of the frontend's status, or the one before */
		if (now && r->ix_tree_stamp && !strcmp(now, r->ix_tree_stamp))
			tree = r->ix_tree;
		else if (now && r->undo_stamp && !strcmp(now, r->undo_stamp))
			tree = r->undo_tree;
		free(now);
		if (tree) {
			st->index = xstrdup(tree);
			return 0;
		}
	}
	/* the error of the command being recorded, before any of ours */
	sb_add(&keep, sb_str(&r->err), r->err.len);
	st->index = index_file_tree(r, before ? before->index : NULL,
				    before ? &uc(r)->was : NULL, &st->stamp);
	if (st->index) {
		sb_release(&keep);
		return 0;
	}
	/*
	 * this fails while the index has conflicts, and then there is
	 * nothing to record
	 */
	for (tries = 0; tries < 20; tries++) {
		struct timespec ts = { 0, 50L * 1000 * 1000 };

		sb_reset(&out);
		if (!git_out(r, &out, "write-tree", NULL)) {
			sb_rtrim(&out);
			st->index = sb_detach(&out);
			rc = 0;
			break;
		}
		/* another git (an editor's, say) holds the index lock */
		if (!strstr(sb_str(&r->err), "index.lock"))
			break;
		nanosleep(&ts, NULL);
	}
	/* keep the error of the command being recorded */
	if (!rc || !report) {
		sb_reset(&r->err);
		sb_add(&r->err, sb_str(&keep), keep.len);
	}
	sb_release(&out);
	sb_release(&keep);
	return rc;
}

static int capture(struct repo *r, struct undo_state *st, bool report)
{
	return capture_head(r, st, report, NULL, NULL);
}

static int undo_capture(struct repo *r, struct undo_state *st)
{
	int rc = capture(r, st, false);

	/*
	 * the index as write-tree left it, read right after it: the stamp
	 * that goes with the tree, for a transaction to compare
	 */
	if (!rc && !st->stamp)
		st->stamp = repo_index_stamp(r);
	test_point("undo:captured");
	return rc;
}

/*
 * The names of the undo refs and the pending one, one per line, sorted.
 * That is one git for-each-ref per command, since undo_begin leaves the
 * list for the first load_refs of undo_end and nothing between them
 * touches the refs. load_refs uses it up.
 */
static int list_refs(struct repo *r, struct strbuf *out)
{
	/* another git carve may have written entries since the lock was free */
	if (uc(r)->refs_lock != r->lock_taken)
		uc(r)->refs_valid = false;
	if (!uc(r)->refs_valid) {
		uc(r)->refs_lock = r->lock_taken;
		sb_reset(&uc(r)->refs);
		if (git_out(r, &uc(r)->refs, "for-each-ref",
			    "--format=%(refname)", UNDO_REFS, UNDO_PENDING,
			    NULL))
			return -1;
		uc(r)->refs_valid = true;
	}
	sb_add(out, sb_str(&uc(r)->refs), uc(r)->refs.len);
	return 0;
}

/* The newest entry's ref in a list_refs answer, or NULL. */
static char *newest_ref(const struct strbuf *refs)
{
	const char *pos = sb_str(refs), *end = pos + refs->len, *l;
	char *last = NULL;
	size_t len;

	while ((l = next_line(&pos, end, &len)))
		if (len > strlen(UNDO_REFS) &&
		    !strncmp(l, UNDO_REFS, strlen(UNDO_REFS))) {
			free(last);
			last = xstrndup(l, len);
		}
	return last;
}

/* Commands that change only the index, where HEAD stays where it was. */
static bool index_only(const char *op)
{
	return op_table[op_by_name(op)].index_only;
}

/*
 * The state before a command. The index tree comes from the newest undo
 * entry when the index file has not changed since it was recorded, which
 * spares a git write-tree (a tenth of a second or more on a kernel tree).
 */
static int capture_before(struct repo *r, struct undo_state *st, const char *op)
{
	struct strbuf last = STRBUF_INIT, refs = STRBUF_INIT;
	char *stamp = repo_index_stamp(r);
	char *newest = NULL;
	const char *s, *t;
	char *head;

	/*
	 * The same index file as after this run's last command has its
	 * tree. HEAD comes from the cat-file worker, since it may have
	 * moved meanwhile.
	 */
	if (stamp && uc(r)->stamp && !strcmp(stamp, uc(r)->stamp)) {
		head = repo_rev(r, "HEAD");
		st->head = head ? head : xstrdup("-");
		st->index = xstrdup(uc(r)->index);
		st->stamp = stamp;
		return 0;
	}
	if (stamp && !list_refs(r, &refs) && (newest = newest_ref(&refs)) &&
	    !repo_cat(r, newest, &last, NULL) &&
	    (s = strstr(sb_str(&last), "\nafter-stamp ")) &&
	    !strncmp(s + 13, stamp, strlen(stamp)) &&
	    s[13 + strlen(stamp)] == '\n' &&
	    (t = strstr(sb_str(&last), "\nafter-index ")) &&
	    strncmp(t + 13, "-\n", 2)) {
		head = repo_rev(r, "HEAD");
		st->head = head ? head : xstrdup("-");
		st->index = xstrndup(t + 13, strcspn(t + 13, "\n"));
		st->stamp = stamp;
		sb_release(&last);
		sb_release(&refs);
		free(newest);
		return 0;
	}
	sb_release(&last);
	sb_release(&refs);
	free(newest);
	free(stamp);
	return undo_capture(r, st);
}

/* Blob id of data, stored in the object database if write. */
static char *hash_data(struct repo *r, const char *data, size_t len, bool write)
{
	struct strbuf out = STRBUF_INIT;

	if (write ? git_in(r, data, len, &out, "hash-object", "--no-filters",
			   "-w", "--stdin", NULL) :
		    git_in(r, data, len, &out, "hash-object", "--no-filters",
			   "--stdin", NULL)) {
		sb_release(&out);
		return NULL;
	}
	sb_rtrim(&out);
	return sb_detach(&out);
}

int undo_ita_paths(struct repo *r, const char *const *paths, size_t n,
		   bool *ita)
{
	struct strbuf out = STRBUF_INIT;
	const char *p, *end;
	size_t i;
	int rc;

	for (i = 0; i < n; i++)
		ita[i] = false;
	if (!n)
		return 0;
	rc = index_ita(r, paths, n, &out);
	p = sb_str(&out);
	end = p + out.len;
	for (; !rc && p < end; p += strlen(p) + 1)
		for (i = 0; i < n; i++)
			if (!strcmp(paths[i], p))
				ita[i] = true;
	sb_release(&out);
	return rc ? repo_err(r, "cannot save the index entries for undo") : 0;
}

/* Mark the files of st from first on that the index has as intent-to-add. */
static int mark_ita(struct repo *r, struct undo_state *st, size_t first)
{
	const char **paths;
	size_t i, n;
	bool *ita;
	int rc;

	if (first >= st->nfiles)
		return 0;
	n = st->nfiles - first;
	paths = xcalloc(n, sizeof(*paths));
	ita = xcalloc(n, sizeof(*ita));
	for (i = 0; i < n; i++)
		paths[i] = st->files[first + i].path;
	rc = undo_ita_paths(r, paths, n, ita);
	for (i = 0; !rc && i < n; i++)
		st->files[first + i].ita = ita[i];
	free(paths);
	free(ita);
	return rc;
}

int undo_capture_files(struct repo *r, struct undo_state *st,
		       const char *const *paths, size_t n, bool write)
{
	size_t i;

	st->files = xrealloc(st->files, (st->nfiles + n) * sizeof(*st->files));
	for (i = 0; i < n; i++) {
		struct undo_file *f = &st->files[st->nfiles];
		struct strbuf data = STRBUF_INIT;
		const char *mode = NULL;
		struct stat s;

		f->path = xstrdup(paths[i]);
		f->blob = NULL;
		if (lstat(paths[i], &s)) {
			mode = "-";
		} else if (S_ISLNK(s.st_mode)) {
			char buf[4096];
			ssize_t k = readlink(paths[i], buf, sizeof(buf));

			if (k >= 0) {
				sb_add(&data, buf, (size_t)k);
				mode = "120000";
			}
		} else if (S_ISREG(s.st_mode) && !read_file(paths[i], &data)) {
			mode = s.st_mode & 0111 ? "100755" : "100644";
		}
		if (mode && strcmp(mode, "-"))
			f->blob = hash_data(r, sb_str(&data), data.len, write);
		else if (mode)
			f->blob = xstrdup("-");
		sb_release(&data);
		if (!f->blob) {
			free(f->path);
			return repo_err(r, "cannot save %s for undo", paths[i]);
		}
		f->mode = xstrdup(mode);
		f->ita = false;
		st->nfiles++;
	}
	/* the state to go back to: which files are intent-to-add */
	return write ? mark_ita(r, st, st->nfiles - n) : 0;
}

static bool same(const char *a, const char *b)
{
	return a && b && !strcmp(a, b);
}

bool undo_state_equal(const struct undo_state *a, const struct undo_state *b)
{
	size_t i;

	if (!same(a->head, b->head) || !same(a->index, b->index) ||
	    ((a->stages || b->stages) && !same(a->stages, b->stages)) ||
	    a->nfiles != b->nfiles)
		return false;
	for (i = 0; i < a->nfiles; i++)
		if (!same(a->files[i].blob, b->files[i].blob) ||
		    !same(a->files[i].mode, b->files[i].mode))
			return false;
	return true;
}

/*
 * The same HEAD and index. An operation that ended where it began (an
 * abort) has nothing to undo, also when its start saved files of the work
 * tree, which the end does not.
 */
static bool same_place(const struct undo_state *a, const struct undo_state *b)
{
	return same(a->head, b->head) && same(a->index, b->index) &&
	       (!(a->stages || b->stages) || same(a->stages, b->stages));
}

/*
 * All of refs/worktree/carve/, the entries oldest first and the pending
 * one, with their commits. One git for-each-ref lists them, and the
 * commits come through the running cat-file.
 */
static int flush(struct repo *r, bool keep_list);

static int load_all(struct repo *r, struct undo_entry **out, size_t *n,
		    struct undo_entry *pending, bool *have_pending)
{
	struct strbuf refs = STRBUF_INIT, obj = STRBUF_INIT;
	size_t len, nv = 0, alloc = 0;
	struct undo_entry *v = NULL;
	const char *pos, *end, *l;

	*have_pending = false;
	if (list_refs(r, &refs)) {
		sb_release(&refs);
		return -1;
	}
	/* used once, as in load_refs */
	uc(r)->refs_valid = false;
	/* the commits through the running cat-file */
	pos = sb_str(&refs);
	end = sb_str(&refs) + refs.len;
	while ((l = next_line(&pos, end, &len))) {
		char *ref = xstrndup(l, len);
		struct undo_entry e;

		sb_reset(&obj);
		if (repo_cat(r, ref, &obj, NULL) ||
		    undo_parse(obj.buf, obj.len, &e)) {
			free(ref);
			continue;
		}
		e.ref = ref;
		if (!strcmp(e.ref, UNDO_PENDING)) {
			*pending = e;
			*have_pending = true;
			continue;
		}
		e.seq = (int)number_or(e.ref + strlen(UNDO_REFS), 0);
		ALLOC_GROW(v, nv + 1, alloc);
		v[nv++] = e;
	}
	sb_release(&refs);
	sb_release(&obj);
	*out = v;
	*n = nv;
	return 0;
}

int undo_list(struct repo *r, struct undo_entry **out, size_t *n)
{
	struct undo_entry pending;
	bool have;
	int rc;

	rc = flush(r, true) ? -1 : load_all(r, out, n, &pending, &have);

	if (!rc && have)
		undo_entry_release(&pending);
	return rc;
}

static int undo_limit(struct repo *r)
{
	return (int)repo_config_range(r, "carve.undoLimit", 50, 0, 10000);
}

/* The state file of an operation spanning several commands exists. */
static bool op_file(struct repo *r)
{
	char *p = carve_path(r, "op");
	struct stat s;
	bool res;

	res = stat(p, &s) == 0;

	free(p);
	return res;
}

/* A git-carve operation spanning several commands is in progress. */
static bool op_active(struct repo *r)
{
	char *orig;
	bool res;

	if (op_file(r))
		return true;
	orig = repo_rev(r, SPLIT_REF);
	res = orig != NULL;
	free(orig);
	return res;
}

/*
 * For record, only the entries' refs and numbers (from list_refs), the
 * pending entry in full, and whether SPLIT_REF exists, which means a split
 * does.
 */
static int load_refs(struct repo *r, struct undo_entry **out, size_t *n,
		     struct undo_entry *pending, bool *have_pending, bool *orig)
{
	struct strbuf refs = STRBUF_INIT, obj = STRBUF_INIT;
	size_t len, nv = 0, alloc = 0;
	struct undo_entry *v = NULL;
	const char *pos, *end, *l;
	int rc = 0;

	*have_pending = *orig = false;
	if (list_refs(r, &refs)) {
		sb_release(&refs);
		return -1;
	}
	/* used once, since what follows may write refs (undo_flush, record) */
	uc(r)->refs_valid = false;
	/*
	 * a split the command began or ended is asked for now, not listed
	 * before
	 */
	*orig = !repo_rev_status(r, SPLIT_REF);
	pos = sb_str(&refs);
	end = sb_str(&refs) + refs.len;
	while ((l = next_line(&pos, end, &len))) {
		struct undo_entry e = { 0 };

		if (len == strlen(UNDO_PENDING) &&
		    !strncmp(l, UNDO_PENDING, len)) {
			if (repo_cat(r, UNDO_PENDING, &obj, NULL) ||
			    undo_parse(obj.buf, obj.len, pending)) {
				rc = -1;
				break;
			}
			pending->ref = xstrdup(UNDO_PENDING);
			*have_pending = true;
			continue;
		}
		e.ref = xstrndup(l, len);
		e.seq = (int)number_or(e.ref + strlen(UNDO_REFS), 0);
		ALLOC_GROW(v, nv + 1, alloc);
		v[nv++] = e;
	}
	sb_release(&refs);
	sb_release(&obj);
	if (rc) {
		undo_list_free(v, nv);
		if (*have_pending)
			undo_entry_release(pending);
		*have_pending = false;
		return rc;
	}
	*out = v;
	*n = nv;
	return 0;
}

/*
 * A commit holding the saved work-tree files by position (f0, f1, ...),
 * which makes git gc keep their blobs. NULL when there are none.
 */
static char *files_commit(struct repo *r, const struct undo_state *before,
			  int *rc)
{
	struct strbuf in = STRBUF_INIT, tree = STRBUF_INIT, out = STRBUF_INIT;
	size_t i;

	*rc = 0;
	for (i = 0; i < before->nfiles; i++)
		if (strcmp(before->files[i].blob, "-"))
			sb_addf(&in, "%s blob %s\tf%zu\n",
				before->files[i].mode, before->files[i].blob,
				i);
	if (!in.len)
		return NULL;
	if (git_in(r, in.buf, in.len, &tree, "mktree", NULL)) {
		*rc = -1;
		goto out;
	}
	sb_rtrim(&tree);
	if (git_env(r, undo_ident, &out, "commit-tree", "--no-gpg-sign", "-m",
		    "carve undo: saved work-tree files", tree.buf, NULL)) {
		*rc = -1;
		goto out;
	}
	sb_rtrim(&out);
out:
	sb_release(&in);
	sb_release(&tree);
	if (*rc) {
		sb_release(&out);
		return NULL;
	}
	return sb_detach(&out);
}

static char *make_commit(struct repo *r, const struct undo_state *before,
			 const char *msg)
{
	struct strbuf out = STRBUF_INIT, e = STRBUF_INIT;
	struct run_opts o = { .env = undo_ident };
	struct argv a = ARGV_INIT;
	char *files;
	int rc;

	files = files_commit(r, before, &rc);
	if (rc)
		return NULL;
	argv_pushl(&a, "commit-tree", "--no-gpg-sign", NULL);
	if (strcmp(before->head, "-"))
		argv_pushl(&a, "-p", before->head, NULL);
	if (files)
		argv_pushl(&a, "-p", files, NULL);
	argv_pushl(&a, "-m", msg, before->index, NULL);
	rc = run_git(&a, &o, &out, &e);
	if (rc)
		git_fail(r, "git commit-tree", &e);
	argv_clear(&a);
	sb_release(&e);
	free(files);
	if (rc) {
		sb_release(&out);
		return NULL;
	}
	sb_rtrim(&out);
	return sb_detach(&out);
}

static int max_seq(const struct undo_entry *v, size_t n)
{
	return n ? v[n - 1].seq : 0;
}

/*
 * Write the entry (op, what, before and after) as number seq, delete the
 * refs in drop, and trim the history to limit, all in one transaction.
 */
static int write_entry(struct repo *r, const char *op, const char *what,
		       const struct undo_state *before,
		       const struct undo_state *after, int seq,
		       struct strbuf *tx, const struct undo_entry *v, size_t n,
		       int limit)
{
	struct strbuf msg = STRBUF_INIT;
	size_t i, keep = 0;
	char *id;
	int rc;

	undo_format(op, what, before, after, -1, &msg);
	id = make_commit(r, before, msg.buf);
	sb_release(&msg);
	if (!id)
		return -1;
	sb_addf(tx, "update %s%08d %s\n", UNDO_REFS, seq, id);
	free(id);
	/* entries below seq that survive tx, and the new one counts too */
	for (i = n; i > 0; i--) {
		const struct undo_entry *e = &v[i - 1];

		if (e->seq >= seq)
			continue;
		if (++keep >= (size_t)limit)
			sb_addf(tx, "delete %s\n", e->ref);
	}
	rc = git_in(r, tx->buf, tx->len, NULL, "update-ref", "--stdin", NULL);
	r->recorded = r->recorded || !rc;
	return rc;
}

/* The state after the last command, for the next one's before state. */
static void remember(struct repo *r, const struct undo_state *after)
{
	free(uc(r)->stamp);
	free(uc(r)->index);
	uc(r)->stamp = uc(r)->index = NULL;
	if (after && after->index && after->stamp) {
		uc(r)->stamp = xstrdup(after->stamp);
		uc(r)->index = xstrdup(after->index);
	}
}

/* An entry kept back for undo_flush. */
struct undo_queued {
	char *op, *what;
	struct undo_state before, after;
	long time;
	char *patch; /* a line stage's patch, else NULL */
	bool reverse, zero;
};

static void undo_queue_free(struct repo *r)
{
	size_t i;

	for (i = 0; i < uc(r)->nq; i++) {
		free(uc(r)->q[i].op);
		free(uc(r)->q[i].what);
		free(uc(r)->q[i].patch);
		undo_state_release(&uc(r)->q[i].before);
		undo_state_release(&uc(r)->q[i].after);
	}
	free(uc(r)->q);
	uc(r)->q = NULL;
	uc(r)->nq = uc(r)->aq = 0;
}

/* A new queued entry of op on what, from the state before (taken over). */
static struct undo_queued *queue_push(struct repo *r, const char *op,
				      const char *what,
				      const struct undo_state *before)
{
	struct undo_queued *q;

	ALLOC_GROW(uc(r)->q, uc(r)->nq + 1, uc(r)->aq);
	q = &uc(r)->q[uc(r)->nq++];
	memset(q, 0, sizeof(*q));
	q->op = xstrdup(op);
	q->what = xstrdup(what);
	q->before = *before;
	r->recorded = true;
	return q;
}

bool undo_queued(const struct repo *r)
{
	return r->undo && r->undo->nq > 0;
}

/*
 * The entry of a line stage begun as_patch is the patch apply_selection
 * applied, when nothing changed the index before it in this command, which
 * makes the index file under the patch the one at undo_begin. The index's
 * tree is never written. What follows the patch (the diffs shown) may
 * write the index again, but only the stat data git refreshes.
 */
static void defer_patch(struct repo *r, struct undo_state *before,
			const char *op, const char *what)
{
	char *now = repo_index_stamp(r);
	struct undo_queued *q;

	if (!r->last_patch.len || !now || !before->stamp ||
	    !same(r->last_patch_from, before->stamp)) {
		if (!same(now, before->stamp))
			repo_warn(r,
				  "'%s' not recorded for undo: the index "
				  "changed in more ways than its lines",
				  op);
		free(now);
		undo_state_release(before);
		return;
	}
	q = queue_push(r, op, what, before);
	q->after.head = xstrdup(before->head);
	q->after.stamp = now;
	q->time = (long)time(NULL);
	q->patch = sb_detach(&r->last_patch);
	q->reverse = r->last_patch_reverse;
	q->zero = r->last_patch_zero;
	memset(before, 0, sizeof(*before));
	/* no tree of the index now, the next command finds its own */
	remember(r, NULL);
}

/*
 * A command that changes only the index, while no operation is in progress
 * and entries are deferred. Capture the state after it with one write-tree
 * and keep the entry for undo_flush, taking over before. Returns false
 * when that does not apply.
 */
static bool defer(struct repo *r, struct undo_state *before, const char *op,
		  const char *what)
{
	struct undo_state after = { 0 };
	struct undo_queued *q;

	if (before->as_patch) {
		defer_patch(r, before, op, what);
		return true;
	}

	if (!r->undo_defer || !uc(r)->quiet || !index_only(op) ||
	    !before->index || before->nfiles || undo_limit(r) <= 0 ||
	    op_file(r))
		return false;
	capture_head(r, &after, false, before->head, before);
	/* index_file_tree read the index for its tree, and its stamp with it */
	if (!after.stamp)
		after.stamp = repo_index_stamp(r);
	remember(r, &after);
	if (!after.index || undo_state_equal(before, &after)) {
		undo_state_release(&after);
		undo_state_release(before);
		return true;
	}
	q = queue_push(r, op, what, before);
	q->after = after;
	q->time = (long)time(NULL);
	memset(before, 0, sizeof(*before));
	return true;
}

/* The commit object of a kept entry, as git commit-tree would write it. */
static void queued_commit(struct repo *r, const struct undo_queued *q,
			  struct strbuf *out)
{
	/* a patch entry keeps no index and gets the empty tree */
	sb_addf(out, "tree %s\n",
		q->patch ? repo_empty_tree(r) : q->before.index);
	if (strcmp(q->before.head, "-"))
		sb_addf(out, "parent %s\n", q->before.head);
	sb_addf(out,
		"author git-carve <git-carve@localhost> %ld +0000\n"
		"committer git-carve <git-carve@localhost> %ld +0000\n\n",
		q->time, q->time);
	undo_format(q->op, q->what, &q->before, &q->after, -1, out);
	if (q->patch)
		sb_addf(out, "patch-reverse %d\npatch-zero %d\npatch:\n%s",
			q->reverse, q->zero, q->patch);
}

/*
 * The list load_refs used, as the transaction tx left it, with its deleted
 * refs out and its new ones in (the newest, sorting last). The record that
 * follows a flush then needs no second git for-each-ref.
 */
static void refs_after(struct repo *r, const struct strbuf *tx)
{
	struct strbuf fresh = STRBUF_INIT, del = STRBUF_INIT;
	const char *pos = sb_str(&uc(r)->refs);
	const char *end;
	const char *l;
	size_t len;

	end = pos + uc(r)->refs.len;

	while ((l = next_line(&pos, end, &len))) {
		sb_reset(&del);
		sb_addf(&del, "delete %.*s\n", (int)len, l);
		if (!strstr(sb_str(tx), del.buf))
			sb_addf(&fresh, "%.*s\n", (int)len, l);
	}
	pos = sb_str(tx);
	end = pos + tx->len;
	while ((l = next_line(&pos, end, &len)))
		if (len > 7 && !strncmp(l, "update ", 7))
			sb_addf(&fresh, "%.*s\n", (int)strcspn(l + 7, " \n"),
				l + 7);
	sb_release(&uc(r)->refs);
	uc(r)->refs = fresh;
	uc(r)->refs_valid = true;
	uc(r)->refs_lock = r->lock_taken;
	sb_release(&del);
}

/* keep_list, since a record follows at once and may use the list as left */
static int flush(struct repo *r, bool keep_list)
{
	struct strbuf paths = STRBUF_INIT, ids = STRBUF_INIT;
	struct strbuf tx = STRBUF_INIT, obj = STRBUF_INIT;
	struct undo_entry *v = NULL, pending;
	size_t n = 0, i, skip, len, keep;
	const char *pos, *end, *l;
	int limit = undo_limit(r);
	bool have_pending, orig;
	char **tmp;
	int rc = 0;
	int seq;

	if (!uc(r)->nq)
		return 0;
	if (load_refs(r, &v, &n, &pending, &have_pending, &orig)) {
		undo_queue_free(r);
		return -1;
	}
	tmp = xcalloc(uc(r)->nq, sizeof(*tmp));
	if (mkdir(r->carve_dir, 0777) && errno != EEXIST) {
		rc = repo_err(r, "cannot create %s: %s", r->carve_dir,
			      strerror(errno));
		goto out;
	}
	/* beyond the limit already, not written at all */
	skip = uc(r)->nq > (size_t)limit ? uc(r)->nq - (size_t)limit : 0;
	/* the commits, all in one git hash-object */
	for (i = skip; i < uc(r)->nq; i++) {
		char name[64];

		snprintf(name, sizeof(name), "undo-%ld-%zu", (long)getpid(), i);
		sb_reset(&obj);
		queued_commit(r, &uc(r)->q[i], &obj);
		tmp[i] = carve_path(r, name);
		if (write_file(tmp[i], obj.buf, obj.len)) {
			rc = repo_err(r, "cannot write %s", tmp[i]);
			goto out;
		}
		sb_addf(&paths, "%s\n", tmp[i]);
	}
	if (git_in(r, paths.buf, paths.len, &ids, "hash-object", "-t", "commit",
		   "-w", "--stdin-paths", NULL)) {
		rc = -1;
		goto out;
	}
	/* one transaction for the new refs and the oldest beyond the limit */
	seq = n ? v[n - 1].seq : 0;
	pos = sb_str(&ids);
	end = pos + ids.len;
	for (i = skip; i < uc(r)->nq && (l = next_line(&pos, end, &len)); i++)
		sb_addf(&tx, "update %s%08d %.*s\n", UNDO_REFS, ++seq, (int)len,
			l);
	keep = uc(r)->nq - skip;
	for (i = n; i > 0; i--)
		if (++keep > (size_t)limit)
			sb_addf(&tx, "delete %s\n", v[i - 1].ref);
	rc = git_in(r, tx.buf, tx.len, NULL, "update-ref", "--stdin", NULL);
	if (!rc && keep_list)
		refs_after(r, &tx);
out:
	for (i = 0; i < uc(r)->nq; i++) {
		if (tmp[i])
			unlink(tmp[i]);
		free(tmp[i]);
	}
	free(tmp);
	undo_queue_free(r);
	undo_list_free(v, n);
	if (have_pending)
		undo_entry_release(&pending);
	sb_release(&paths);
	sb_release(&ids);
	sb_release(&tx);
	sb_release(&obj);
	return rc;
}

int undo_flush(struct repo *r)
{
	return flush(r, false);
}

/*
 * The state after op: what its transaction published when it had one,
 * since another git may have changed the index since, else the index and
 * the files as they are.
 */
/* The file of path an operation owned (worktree.c), or NULL. */
static const struct txn_file *owned_file(const struct repo *r, const char *path)
{
	size_t i;

	for (i = 0; i < r->txn_nfiles; i++)
		if (!strcmp(r->txn_files[i].path, path))
			return &r->txn_files[i];
	return NULL;
}

/* An owned image as a file of an undo state: its blob, written if write. */
static int owned_image(struct repo *r, const char *path,
		       const struct strbuf *data, unsigned mode, bool write,
		       struct undo_file *f)
{
	f->path = xstrdup(path);
	f->ita = false;
	if (!mode) {
		f->blob = xstrdup("-");
		f->mode = xstrdup("-");
		return 0;
	}
	f->mode = xstrdup(S_ISLNK(mode) ? "120000" :
			  mode & 0111	? "100755" :
					  "100644");
	f->blob = hash_data(r, sb_str(data), data->len, write);
	return f->blob ? 0 : -1;
}

/*
 * The files of before after the operation: those it owned as it left
 * them, the others as they are now.
 */
static int capture_after_files(struct repo *r, const struct undo_state *before,
			       struct undo_state *after)
{
	size_t i;

	for (i = 0; i < before->nfiles; i++) {
		const char *p = before->files[i].path;
		const struct txn_file *o = owned_file(r, p);

		if (!o) {
			if (undo_capture_files(r, after, &p, 1, false))
				return -1;
			continue;
		}
		after->files =
			xrealloc(after->files,
				 (after->nfiles + 1) * sizeof(*after->files));
		if (owned_image(r, p, &o->made, o->made_mode, false,
				&after->files[after->nfiles++]))
			return -1;
	}
	return 0;
}

static void capture_after(struct repo *r, const struct undo_state *before,
			  const char *op, struct undo_state *after)
{
	if (r->op_head && r->op_index) {
		/*
		 * the HEAD and index the operation made (an amend), not the
		 * repository now: no write-tree, whose hooks could change it
		 */
		after->head = xstrdup(r->op_head);
		after->index = xstrdup(r->op_index);
	} else if (before && before->head && r->txn_done && r->txn_after &&
		   (index_only(op) || r->txn_nfiles)) {
		/*
		 * what the transaction published, not the index now, which
		 * another git may have changed since
		 */
		after->head = xstrdup(before->head);
		after->index = xstrdup(r->txn_after);
	} else {
		capture_head(r, after, false,
			     before && before->head && index_only(op) ?
				     before->head :
				     NULL,
			     before);
	}
	/* a state that cannot be captured is not recorded */
	if (before && before->nfiles && capture_after_files(r, before, after)) {
		free(after->index);
		after->index = NULL;
	}
	/* the index as it is now, after the write-tree above */
	if (r->op_index) {
		after->stamp = xstrdup(r->op_stamp ? r->op_stamp : "-");
		return;
	}
	/* index_file_tree read the index for its tree, and its stamp with it */
	if (after->stamp)
		return;
	after->stamp =
		r->txn_done && r->txn_after && after->index &&
				!strcmp(after->index, r->txn_after) ?
			xstrdup(r->txn_after_stamp ? r->txn_after_stamp : "-") :
			repo_index_stamp(r);
}

/*
 * The work of undo_end. With before NULL it only settles a finished
 * operation.
 */
static int record(struct repo *r, const struct undo_state *before,
		  const char *op, const char *what)
{
	struct undo_entry *v = NULL, pending;
	struct undo_state after = { 0 };
	bool have_pending, active, orig;
	struct strbuf tx = STRBUF_INIT;
	int limit = undo_limit(r);
	size_t n = 0, i;
	int rc = 0;

	if (limit <= 0)
		return 0;
	/* entries kept back come first */
	if (flush(r, true))
		return -1;
	if (load_refs(r, &v, &n, &pending, &have_pending, &orig))
		return -1;
	capture_after(r, before, op, &after);
	active = op_file(r) || orig;

	if (have_pending && !active) {
		/* the operation ended, fold it and what happened inside */
		/* seq pending_seq + 1 is overwritten by the folded entry */
		for (i = 0; i < n; i++)
			if (v[i].seq > pending.pending_seq + 1 ||
			    (v[i].seq == pending.pending_seq + 1 &&
			     (!after.index ||
			      same_place(&pending.before, &after))))
				sb_addf(&tx, "delete %s\n", v[i].ref);
		sb_addf(&tx, "delete %s\n", UNDO_PENDING);
		/*
		 * the files saved at the start, as the end leaves them, so
		 * that undo puts them back (the end is a continue)
		 */
		if (after.index && pending.before.nfiles && !after.nfiles &&
		    capture_after_files(r, &pending.before, &after))
			sb_reset(&r->err);
		if (after.index && !same_place(&pending.before, &after))
			rc = write_entry(r, pending.op, pending.what,
					 &pending.before, &after,
					 pending.pending_seq + 1, &tx, v, n,
					 limit);
		else
			rc = git_in(r, tx.buf, tx.len, NULL, "update-ref",
				    "--stdin", NULL);
	} else if (!before || !before->index) {
		/* nothing to record */
	} else if (!have_pending && active) {
		/* an operation began, remember where it started */
		struct strbuf msg = STRBUF_INIT;
		char *id;

		undo_format(op, what, before, &after, max_seq(v, n), &msg);
		id = make_commit(r, before, msg.buf);
		sb_release(&msg);
		rc = id ? git_quiet(r, "update-ref", UNDO_PENDING, id, NULL) :
			  -1;
		free(id);
	} else if (after.index && !undo_state_equal(before, &after)) {
		rc = write_entry(r, op, what, before, &after, max_seq(v, n) + 1,
				 &tx, v, n, limit);
	}
	/* the next command's before state, while the index file stays */
	remember(r, rc ? NULL : &after);
	uc(r)->quiet = !rc && !active;
	sb_release(&tx);
	undo_state_release(&after);
	undo_list_free(v, n);
	if (have_pending)
		undo_entry_release(&pending);
	return rc;
}

int undo_begin(struct repo *r, struct undo_state *before, const char *op)
{
	/* what an operation before this one owned is no part of it */
	repo_txn_forget(r);
	r->recorded = false;
	sb_reset(&r->undo_what);
	/* a patch from a command before this one is no part of it */
	sb_reset(&r->last_patch);
	free(r->last_patch_from);
	r->last_patch_from = NULL;
	/*
	 * A line stage the caller vouches for, kept back as its patch.
	 * HEAD and the index file's stamp now are all it needs, without a
	 * tree.
	 */
	if (before->as_patch && r->undo_defer && uc(r)->quiet &&
	    index_only(op) && undo_limit(r) > 0 && !op_file(r)) {
		char *head = repo_rev(r, "HEAD");

		before->head = head ? head : xstrdup("-");
		before->stamp = repo_index_stamp(r);
		return 0;
	}
	before->as_patch = false;
	if (capture_before(r, before, op))
		return -1;
	index_save_if(r, &uc(r)->was, before->index ? before->stamp : NULL);
	return 0;
}

/* The index entries of path, "<mode> <blob> <stage>" separated by ",". */
static char *path_stages(struct repo *r, const char *path)
{
	struct strbuf out = STRBUF_INIT, v = STRBUF_INIT;
	const char *p, *end;

	if (index_ls(r, &path, 1, '\0', &out)) {
		sb_release(&out);
		return NULL;
	}
	p = sb_str(&out);
	end = p + out.len;
	while (p < end) {
		size_t len = strlen(p), meta = strcspn(p, "\t");

		sb_addf(&v, "%s%.*s", v.len ? "," : "", (int)meta, p);
		p += len + 1;
	}
	sb_release(&out);
	if (!v.len)
		sb_adds(&v, "-");
	return sb_detach(&v);
}

int undo_conflict_begin(struct repo *r, struct undo_state *before,
			const char *path)
{
	char *head = repo_rev(r, "HEAD");

	memset(before, 0, sizeof(*before));
	before->head = head ? head : xstrdup("-");
	/*
	 * the entry's commit needs a tree, and HEAD's will do since no
	 * tree holds a conflict
	 */
	before->index = head ? repo_rev(r, "HEAD^{tree}") :
			       xstrdup(repo_empty_tree(r));
	before->stages = path_stages(r, path);
	if (!before->index || !before->stages ||
	    undo_capture_files(r, before, &path, 1, true)) {
		undo_state_release(before);
		return repo_err(r, SAVE_FAILED_MSG, path);
	}
	return 0;
}

void undo_conflict_end(struct repo *r, struct undo_state *before,
		       const char *path)
{
	struct strbuf tx = STRBUF_INIT, keep = STRBUF_INIT;
	struct undo_entry *v = NULL, pending;
	char *head = repo_rev(r, "HEAD");
	struct undo_state after = { 0 };
	int limit = undo_limit(r);
	bool have_pending, orig;
	size_t n = 0;

	/* the error of the command, if any, stays */
	sb_add(&keep, sb_str(&r->err), r->err.len);
	after.head = head ? head : xstrdup("-");
	after.stages = path_stages(r, path);
	if (!before->stages || limit <= 0 || !after.stages ||
	    undo_capture_files(r, &after, &path, 1, false) ||
	    undo_state_equal(before, &after) ||
	    load_refs(r, &v, &n, &pending, &have_pending, &orig))
		goto out;
	if (write_entry(r, "resolve", path, before, &after, max_seq(v, n) + 1,
			&tx, v, n, limit))
		repo_warn(r, "could not record 'resolve' for undo: %s",
			  repo_err_text(r));
	undo_list_free(v, n);
	if (have_pending)
		undo_entry_release(&pending);
out:
	sb_reset(&r->err);
	sb_add(&r->err, sb_str(&keep), keep.len);
	uc(r)->refs_valid = false;
	remember(r, NULL);
	sb_release(&tx);
	sb_release(&keep);
	undo_state_release(&after);
	undo_state_release(before);
}

void undo_end(struct repo *r, struct undo_state *before, const char *op,
	      const char *what)
{
	bool deferred;

	/* the operation's own words, the scope of a move */
	what = r->undo_what.len ? r->undo_what.buf : what;
	deferred = defer(r, before, op, what);

	/* the list undo_begin read is not good beyond this command */
	if (!deferred && record(r, before, op, what))
		repo_warn(r, "could not record '%s' for undo: %s", op,
			  repo_err_text(r));
	uc(r)->refs_valid = false;
	undo_state_release(before);
}

/* Create the directories leading to path. */
static void make_parents(const char *path)
{
	char *p = xstrdup(path), *s;

	for (s = strchr(p, '/'); s; s = strchr(s + 1, '/')) {
		*s = '\0';
		mkdir(p, 0777);
		*s = '/';
	}
	free(p);
}

/* Write f's image data (fetch_image) at its path, or remove it. */
static int write_image(struct repo *r, const struct undo_file *f,
		       const struct strbuf *data)
{
	struct stat s;

	if (!strcmp(f->blob, "-")) {
		if (unlink(f->path) && errno != ENOENT)
			return repo_err(r, "cannot remove %s: %s", f->path,
					strerror(errno));
		return 0;
	}
	make_parents(f->path);
	if (!lstat(f->path, &s) &&
	    (S_ISLNK(s.st_mode) || !strcmp(f->mode, "120000")))
		unlink(f->path);
	if (!strcmp(f->mode, "120000")) {
		if (symlink(sb_str(data), f->path))
			goto fail;
	} else {
		if (write_file(f->path, sb_str(data), data->len))
			goto fail;
		if (!stat(f->path, &s)) {
			mode_t m = s.st_mode & 0777;

			/*
			 * x where r is, like git checkout, with the umask
			 * applied
			 */
			m = !strcmp(f->mode, "100755") ? m | (m & 0444) >> 2 :
							 m & ~(mode_t)0111;
			chmod(f->path, m);
		}
	}
	return 0;
fail:
	return repo_err(r, "cannot restore %s: %s", f->path, strerror(errno));
}

/* The bytes of a saved work-tree file (none when it did not exist). */
static int fetch_image(struct repo *r, const struct undo_file *f,
		       struct strbuf *data)
{
	if (!strcmp(f->blob, "-"))
		return 0;
	return git_out(r, data, "cat-file", "blob", f->blob, NULL);
}

/* Put a saved work-tree file back (or remove it if it did not exist). */
static int restore_file(struct repo *r, const struct undo_file *f)
{
	struct strbuf data = STRBUF_INIT;
	int rc = fetch_image(r, f, &data) ? -1 : write_image(r, f, &data);

	sb_release(&data);
	return rc;
}

/*
 * Make the index the tree want, touching only the paths that differ from
 * the tree it is now (cur): git read-tree would drop the stat data of
 * every entry, and the next status would hash the whole tree again.
 */
static int restore_index(struct repo *r, const char *cur, const char *want)
{
	struct strbuf raw = STRBUF_INIT, info = STRBUF_INIT;
	const char *p, *end;
	int rc = -1;

	if (!strcmp(cur, want))
		return 0;
	if (git_out(r, &raw, "diff-tree", "-r", "-z", "--raw", "--no-renames",
		    cur, want, NULL))
		goto out;
	/* ":<mode> <mode> <sha> <sha> <status>\0<path>\0" */
	p = sb_str(&raw);
	end = p + raw.len;
	while (p < end && *p == ':') {
		const char *meta = p, *path;
		char mode[8], sha[65], st;

		p = memchr(p, '\0', (size_t)(end - p));
		if (!p)
			break;
		path = ++p;
		p = memchr(p, '\0', (size_t)(end - p));
		if (!p)
			break;
		p++;
		if (sscanf(meta, ":%*s %7s %*s %64s %c", mode, sha, &st) != 3)
			goto out;
		if (st == 'D')
			sb_addf(&info, "0 %s\t%s", sha, path);
		else
			sb_addf(&info, "%s %s\t%s", mode, sha, path);
		sb_addch(&info, '\0');
	}
	/* hooks off: the copy must be exactly the index restored */
	rc = git_in(r, info.buf, info.len, NULL, "-c",
		    "core.hooksPath=/dev/null", "update-index", "-z",
		    "--index-info", NULL) ?
		     -1 :
		     0;
out:
	sb_release(&raw);
	sb_release(&info);
	return rc;
}

/*
 * Undo a line stage kept as its patch by applying the patch the other way
 * round. git apply changes all or nothing, and a patch that does not fit
 * any more because the lines changed leaves the index as it is.
 */
static int undo_patch_entry(struct repo *r, const struct undo_entry *e,
			    bool force, struct strbuf *done)
{
	struct strbuf patch = STRBUF_INIT, tx = STRBUF_INIT;
	char *head = repo_rev(r, "HEAD");
	int rc = -1;

	if (!force && !same(head ? head : "-", e->after.head)) {
		repo_err(r, HEAD_MOVED_MSG, e->op);
		goto out;
	}
	sb_adds(&patch, e->patch);
	if (apply_patch_zero(r, &patch, !e->patch_reverse, e->patch_zero)) {
		repo_err(r,
			 "the index has changed since '%s': its lines are "
			 "no longer as it left them",
			 e->op);
		goto out;
	}
	sb_addf(&tx, "delete %s\n", e->ref);
	if (git_in(r, tx.buf, tx.len, NULL, "update-ref", "--stdin", NULL))
		goto out;
	if (done)
		sb_addf(done, "%s%s%s", e->op, *e->what ? " " : "", e->what);
	remember(r, NULL);
	rc = 0;
out:
	free(head);
	sb_release(&patch);
	sb_release(&tx);
	return rc;
}

/*
 * Undo taking a side of a conflict. The file and the path's index entries,
 * the unmerged stages, come back as they were.
 */
static int undo_conflict_entry(struct repo *r, const struct undo_entry *e,
			       bool force, struct strbuf *done)
{
	const struct undo_file *f = e->before.nfiles ? &e->before.files[0] :
						       NULL;
	struct undo_state cur = { 0 };
	struct strbuf info = STRBUF_INIT, tx = STRBUF_INIT;
	char *stages = NULL;
	const char *p;
	int rc = -1;

	if (!f || !e->after.nfiles)
		return repo_err(r, "the undo entry of '%s' is damaged", e->op);
	p = f->path;
	stages = path_stages(r, p);
	if (!force && (!same(stages, e->after.stages) ||
		       undo_capture_files(r, &cur, &p, 1, false) ||
		       !same(cur.files[0].blob, e->after.files[0].blob))) {
		repo_err(r,
			 "%s has changed since '%s' (use --force to undo it "
			 "anyway, which overwrites it)",
			 p, e->op);
		goto out;
	}
	/* mode 0 drops every entry of the path, then the old ones go in */
	sb_addf(&info, "0 %s\t%s", repo_empty_tree(r), p);
	sb_addch(&info, '\0');
	if (strcmp(e->before.stages, "-")) {
		const char *s = e->before.stages;

		while (*s) {
			/* "<mode> <blob> <stage>" */
			const char *st, *blob = strchr(s, ' ');
			size_t len = strcspn(s, ",");
			int stage;

			st = blob ? strchr(blob + 1, ' ') : NULL;

			if (!st || st > s + len ||
			    parse_int(st + 1, NULL, &stage))
				goto out;
			sb_addf(&info, "%.*s %.*s %d\t%s", (int)(blob - s), s,
				(int)(st - blob - 1), blob + 1, stage, p);
			sb_addch(&info, '\0');
			s += len + (s[len] == ',');
		}
	}
	if (restore_file(r, f) ||
	    git_in(r, info.buf, info.len, NULL, "update-index", "-z",
		   "--index-info", NULL))
		goto out;
	sb_addf(&tx, "delete %s\n", e->ref);
	if (git_in(r, tx.buf, tx.len, NULL, "update-ref", "--stdin", NULL))
		goto out;
	if (done)
		sb_addf(done, "%s %s", e->op, e->what);
	remember(r, NULL);
	rc = 0;
out:
	free(stages);
	undo_state_release(&cur);
	sb_release(&info);
	sb_release(&tx);
	return rc;
}

/* Wait up to a second for another git's index.lock to go away. */
static void wait_index_lock(struct repo *r)
{
	const char *idx = repo_git_path(r, "index");
	struct strbuf lock = STRBUF_INIT;
	struct stat st;
	int tries;

	if (!idx)
		return;
	sb_addf(&lock, "%s.lock", idx);
	for (tries = 0; tries < 20 && !stat(lock.buf, &st); tries++) {
		struct timespec ts = { 0, 50L * 1000 * 1000 };

		nanosleep(&ts, NULL);
	}
	sb_release(&lock);
}

/*
 * The intent-to-add entries of st again, one git for all, once their
 * files are back.
 */
static int put_ita(struct repo *r, const struct undo_state *st)
{
	struct argv a = ARGV_INIT;
	size_t i, n = 0;
	int rc = 0;

	argv_pushl(&a, "-c", "core.hooksPath=/dev/null", "--literal-pathspecs",
		   "add", "-N", "--", NULL);
	for (i = 0; i < st->nfiles; i++)
		if (st->files[i].ita && strcmp(st->files[i].blob, "-")) {
			argv_push(&a, st->files[i].path);
			n++;
		}
	if (n)
		rc = git_argv(r, &a, NULL, NULL);
	argv_clear(&a);
	return rc;
}

/* The state of the index and HEAD now, on the copy of a transaction. */
static int current_state(struct repo *r, const struct undo_entry *e,
			 struct undo_state *cur)
{
	char *stamp = repo_index_stamp(r);
	bool known = stamp && e->after.stamp && e->after.index &&
		     !strcmp(stamp, e->after.stamp);

	free(stamp);
	if (known) {
		/*
		 * the index file the entry left behind has its tree,
		 * without git
		 */
		char *head = repo_rev(r, "HEAD");

		cur->head = head ? head : xstrdup("-");
		cur->index = xstrdup(e->after.index);
	} else if (capture(r, cur, true)) {
		struct strbuf u = STRBUF_INIT;

		/* say why, a conflict or git's own error such as a lock */
		if (!git_out(r, &u, "ls-files", "-u", NULL) && u.len)
			repo_err(r, "the index has conflicts; resolve them "
				    "first");
		sb_release(&u);
		return -1;
	}
	return 0;
}

/* Whether the state now is the entry's after state, else why not. */
static int still_after(struct repo *r, const struct undo_entry *e,
		       struct undo_state *cur)
{
	size_t i;

	if (!same(cur->head, e->after.head))
		return repo_err(r, HEAD_MOVED_MSG, e->op);
	if (!same(cur->index, e->after.index))
		return repo_err(r,
				"the index has changed since '%s' (use "
				"--force to undo it anyway)",
				e->op);
	for (i = 0; i < e->after.nfiles; i++) {
		const struct undo_file *f = &e->after.files[i];
		const char *p = f->path;

		if (undo_capture_files(r, cur, &p, 1, false))
			return -1;
		if (!same(cur->files[i].blob, f->blob) ||
		    !same(cur->files[i].mode, f->mode))
			return repo_err(r,
					"%s has changed since '%s' (use "
					"--force to undo it anyway, which "
					"overwrites it)",
					p, e->op);
	}
	return 0;
}

/* Whether the file at p is f (its blob and mode, or none for "-"). */
static bool file_is(struct repo *r, const char *p, const struct undo_file *f)
{
	struct undo_state now = { 0 };
	bool same_file;

	if (undo_capture_files(r, &now, &p, 1, false))
		return false;
	same_file = same(now.files[0].blob, f->blob) &&
		    same(now.files[0].mode, f->mode);
	undo_state_release(&now);
	return same_file;
}

/* A work-tree file as undo found it, to put back when undo fails. */
struct kept_file {
	const char *path;
	struct strbuf data;
	mode_t mode; /* 0 when there was none */
};

static int keep_file(const char *path, struct kept_file *k)
{
	struct stat s;

	k->path = path;
	k->data = (struct strbuf)STRBUF_INIT;
	k->mode = 0;
	if (lstat(path, &s))
		return errno == ENOENT ? 0 : -1;
	k->mode = s.st_mode;
	if (S_ISLNK(s.st_mode)) {
		char buf[4096];
		ssize_t n = readlink(path, buf, sizeof(buf));

		if (n < 0)
			return -1;
		sb_add(&k->data, buf, (size_t)n);
		return 0;
	}
	return S_ISREG(s.st_mode) ? read_file(path, &k->data) : -1;
}

static void put_kept(const struct kept_file *k)
{
	unlink(k->path);
	if (!k->mode)
		return;
	if (S_ISLNK(k->mode)) {
		if (symlink(sb_str(&k->data), k->path))
			return;
		return;
	}
	if (!write_file(k->path, k->data.buf, k->data.len))
		chmod(k->path, k->mode & 07777);
}

/*
 * The files of e back as they were before it, each only while it is still
 * as e left it (checked right before it is written): a save of another
 * program since makes undo fail. *kept holds what was there, *n how many.
 */
static int restore_files(struct repo *r, const struct undo_entry *e, bool force,
			 struct kept_file *kept, size_t *n)
{
	size_t i;

	struct strbuf data = STRBUF_INIT;
	int rc = 0;

	*n = 0;
	for (i = 0; i < e->before.nfiles && !rc; i++) {
		const struct undo_file *f = &e->before.files[i];
		const char *p = f->path;

		/* the image first, so that the check is right before the write */
		sb_reset(&data);
		if (fetch_image(r, f, &data)) {
			rc = -1;
			break;
		}
		test_point("undo:file");
		if (!force && i < e->after.nfiles &&
		    !file_is(r, p, &e->after.files[i])) {
			rc = repo_err(
				r, "%s has changed since '%s': nothing undone",
				p, e->op);
			break;
		}
		if (keep_file(p, &kept[i])) {
			rc = repo_err(r, "cannot read %s", p);
			break;
		}
		(*n)++;
		rc = write_image(r, f, &data);
	}
	sb_release(&data);
	return rc;
}

/*
 * Undo an entry of before and after states. The check and the index put
 * back run on the copy of a transaction, which becomes the index only when
 * no other git wrote it since (change/txn.h). Each file goes back only
 * while it is as the entry left it. HEAD then moves back only from the
 * HEAD that was checked, the old value in update-ref, and the entry goes
 * with it. When any step fails, the files and the index go back to what
 * they were, as far as nobody else changed them, and the entry stays.
 */
static int undo_tree_entry(struct repo *r, const struct undo_entry *e,
			   bool force, struct strbuf *done)
{
	struct strbuf tx = STRBUF_INIT, m = STRBUF_INIT;
	struct undo_state cur = { 0 }, now = { 0 };
	struct txn t = TXN_INIT;
	struct kept_file *kept;
	bool published = false;
	size_t i, nkept = 0;
	int rc = -1;

	kept = xcalloc(e->before.nfiles + 1, sizeof(*kept));
	/* the index before and after, for txn_revert */
	r->txn_keep = true;
	if (txn_begin(r, &t))
		goto out;
	if (current_state(r, e, &cur) || (!force && still_after(r, e, &cur)) ||
	    restore_index(r, cur.index, e->before.index) ||
	    restore_files(r, e, force, kept, &nkept) ||
	    put_ita(r, &e->before)) {
		txn_abort(r, &t);
		goto fail;
	}
	test_point("undo:publish");
	if (txn_commit(r, &t))
		goto fail;
	published = true;
	/* HEAD back from the HEAD checked, and the entry gone, in one */
	if (strcmp(cur.head, e->before.head)) {
		if (!strcmp(e->before.head, "-"))
			sb_addf(&tx, "delete HEAD %s\n", cur.head);
		else if (!strcmp(cur.head, "-"))
			sb_addf(&tx, "update HEAD %s\n", e->before.head);
		else
			sb_addf(&tx, "update HEAD %s %s\n", e->before.head,
				cur.head);
	}
	sb_addf(&tx, "delete %s\n", e->ref);
	sb_addf(&m, "carve: undo %s", e->op);
	test_point("undo:refs");
	if (git_in(r, tx.buf, tx.len, NULL, "update-ref", "-m", m.buf,
		   "--stdin", NULL))
		goto fail;
	if (done)
		sb_addf(done, "%s%s%s", e->op, *e->what ? " " : "", e->what);
	/* the next command starts from the state undone to */
	now.head = xstrdup(e->before.head);
	now.index = xstrdup(e->before.index);
	now.stamp = repo_index_stamp(r);
	remember(r, &now);
	rc = 0;
	goto out;
fail: {
	/* everything back, and the error of the step that failed */
	struct strbuf keep = STRBUF_INIT;

	sb_add(&keep, sb_str(&r->err), r->err.len);
	/* each only while it is what undo wrote: a save since stays */
	for (i = nkept; i > 0; i--) {
		if (file_is(r, kept[i - 1].path, &e->before.files[i - 1]))
			put_kept(&kept[i - 1]);
		else
			repo_warn(r,
				  "warning: %s changed since undo wrote it, "
				  "and it stays as it is now\n",
				  kept[i - 1].path);
	}
	if (published && txn_revert(r))
		repo_warn(r, "and the index stays undone: %s\n",
			  sb_str(&r->err));
	sb_reset(&r->err);
	sb_add(&r->err, sb_str(&keep), keep.len);
	sb_release(&keep);
}
out:
	/* nothing of this transaction is for an undo entry */
	repo_txn_forget(r);
	repo_txn_unkeep(r);
	for (i = 0; i < nkept; i++)
		sb_release(&kept[i].data);
	free(kept);
	undo_state_release(&now);
	undo_state_release(&cur);
	sb_release(&tx);
	sb_release(&m);
	return rc;
}

static int revert_newest(struct repo *r, bool force, struct strbuf *done)
{
	struct undo_entry *v = NULL, pending, *e;
	bool have_pending;
	size_t n = 0;
	int rc = -1;

	if (flush(r, true) || load_all(r, &v, &n, &pending, &have_pending))
		return -1;
	/* fold an operation that ended outside git carve first */
	if (have_pending && !op_active(r)) {
		undo_list_free(v, n);
		undo_entry_release(&pending);
		v = NULL;
		n = 0;
		if (record(r, NULL, NULL, NULL) ||
		    load_all(r, &v, &n, &pending, &have_pending))
			return -1;
	}
	if (!n || (have_pending && v[n - 1].seq <= pending.pending_seq)) {
		if (have_pending)
			repo_err(r,
				 "nothing to undo since the %s in progress "
				 "began; {abort} undoes it",
				 pending.op);
		else
			repo_err(r, "nothing to undo");
		goto out;
	}
	e = &v[n - 1];
	/*
	 * a step of the operation in progress (its continue) taken back
	 * alone leaves it half done, unseen: abort takes all of it back
	 */
	if (have_pending && !strcmp(e->op, "continue")) {
		repo_err(r,
			 "the %s in progress goes on from this step: {abort} "
			 "takes all of it back, {finish} goes on",
			 pending.op);
		goto out;
	}
	/* the commits it would take back, pushed since */
	if (strcmp(e->before.head, e->after.head) &&
	    publish_refuse(r,
			   strcmp(e->before.head, "-") ? e->before.head : NULL,
			   "HEAD"))
		goto out;
	/* another git (an editor's, a background status) may hold the index */
	wait_index_lock(r);
	if (e->patch) {
		rc = undo_patch_entry(r, e, force, done);
		goto out;
	}
	if (e->before.stages) {
		rc = undo_conflict_entry(r, e, force, done);
		goto out;
	}
	rc = undo_tree_entry(r, e, force, done);
	if (!rc && !strcmp(e->op, "commit"))
		draft_keep(r, e->after.head);
out:
	undo_list_free(v, n);
	if (have_pending)
		undo_entry_release(&pending);
	return rc;
}

int undo_gc(struct repo *r, bool act, struct strbuf *out)
{
	struct undo_entry *v = NULL, pending = { 0 };
	struct strbuf tx = STRBUF_INIT;
	size_t n = 0, i, keep = 0;
	int limit = undo_limit(r);
	bool have_pending;
	int rc = 0;

	if (flush(r, true) || load_all(r, &v, &n, &pending, &have_pending))
		return -1;
	if (have_pending && !op_active(r)) {
		sb_addf(out,
			"%s the undo steps of the finished %s into one "
			"entry\n",
			act ? "folded" : "would fold", pending.op);
		if (act)
			rc = record(r, NULL, NULL, NULL);
	}
	if (limit > 0) {
		for (i = n; i > 0; i--) {
			if (++keep <= (size_t)limit)
				continue;
			sb_addf(&tx, "delete %s\n", v[i - 1].ref);
			sb_addf(out,
				"%s undo entry %d (%s), beyond "
				"carve.undoLimit %d\n",
				act ? "removed" : "would remove", v[i - 1].seq,
				v[i - 1].op, limit);
		}
		if (act && tx.len && !rc)
			rc = git_in(r, tx.buf, tx.len, NULL, "update-ref",
				    "--stdin", NULL);
	}
	sb_release(&tx);
	undo_list_free(v, n);
	if (have_pending)
		undo_entry_release(&pending);
	return rc;
}

int undo_last(struct repo *r, bool force, struct strbuf *done)
{
	int rc;

	if (carve_lock(r, "undo"))
		return -1;
	rc = revert_newest(r, force, done);
	carve_unlock(r);
	return rc;
}

static int run_recorded(struct repo *r, const struct op_info *op,
			const char *const *paths, size_t n, const char *what,
			int (*fn)(struct repo *r, void *arg), void *arg)
{
	struct undo_state before = { 0 };
	int rc;

	undo_begin(r, &before, op->name);
	if (op->undo == UNDO_WORKTREE && n &&
	    undo_capture_files(r, &before, paths, n, true)) {
		undo_state_release(&before);
		return repo_err(r, SAVE_FAILED_MSG, paths[0]);
	}
	r->untouched = false;
	undo_txn_expect(r, &before, op->name);
	test_point("undo:begun");
	rc = fn(r, arg);
	if (rc < 0 && r->untouched) {
		/* nothing of this operation to undo, and nobody else's */
		undo_state_release(&before);
		repo_txn_forget(r);
		return rc;
	}
	test_point("undo:after");
	if (!undo_txn_take(r, &before)) {
		undo_state_release(&before);
		repo_txn_forget(r);
		return rc;
	}
	test_point("undo:record");
	undo_end(r, &before, op->name, what);
	repo_txn_forget(r);
	return rc;
}

void undo_txn_expect(struct repo *r, const struct undo_state *before,
		     const char *op)
{
	/* a transaction of the operation tells what it began and published */
	repo_txn_forget(r);
	if (!before->index)
		return;
	/* for any change of the index from there, by stamp */
	if (before->stamp) {
		r->undo_tree = xstrdup(before->index);
		r->undo_stamp = xstrdup(before->stamp);
	}
	if (!index_only(op) && op_table[op_by_name(op)].undo != UNDO_WORKTREE)
		return;
	/* the index the before state's tree is of */
	r->txn_expect = xstrdup(before->stamp ? before->stamp : "-");
}

/* An operation with no undo entry, since its index has no tree. */
#define NOT_RECORDED_CONFLICTS_MSG \
	"not recorded for undo: the index has conflicts"

bool undo_txn_take(struct repo *r, struct undo_state *before)
{
	size_t i;

	/*
	 * a transaction that began on an index without a tree (a merge's
	 * conflict stages) has no before state that undo could restore
	 */
	/*
	 * an amend published an index without a tree (a hook left conflict
	 * entries): no entry, rather than one with the tree of a later index
	 */
	if (r->op_lost) {
		repo_warn(r, "not recorded for undo: its end state could not "
			     "be read");
		return false;
	}
	if (r->op_head && !r->op_index) {
		repo_warn(r, NOT_RECORDED_CONFLICTS_MSG);
		return false;
	}
	if (r->op_before) {
		free(before->index);
		before->index = xstrdup(r->op_before);
	}
	if (r->txn_done && r->txn_expect && !r->txn_before) {
		repo_warn(r, NOT_RECORDED_CONFLICTS_MSG);
		return false;
	}
	if (!r->txn_done || !r->txn_before)
		return true;
	free(before->index);
	before->index = xstrdup(r->txn_before);
	/* the files as the operation found them, not as undo saved them */
	for (i = 0; i < before->nfiles; i++) {
		struct undo_file *f = &before->files[i];
		const struct txn_file *o = owned_file(r, f->path);
		struct undo_file now;

		if (!o)
			continue;
		if (owned_image(r, f->path, &o->was, o->was_mode, true, &now)) {
			free(now.path);
			free(now.blob);
			free(now.mode);
			continue;
		}
		free(f->path);
		free(f->blob);
		free(f->mode);
		*f = now;
		f->ita = o->ita;
	}
	return true;
}

int undo_run(struct repo *r, enum op_id id, const char *const *paths, size_t n,
	     const char *what, int (*fn)(struct repo *r, void *arg), void *arg)
{
	const struct op_info *op = &op_table[id];
	int rc;

	if (op->undo == UNDO_NONE)
		return fn(r, arg);
	/* one operation of git carve at a time, its undo entry included */
	if (carve_lock(r, op->name))
		return -1;
	rc = run_recorded(r, op, paths, n, what, fn, arg);
	carve_unlock(r);
	return rc;
}
