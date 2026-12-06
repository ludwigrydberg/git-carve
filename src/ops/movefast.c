// SPDX-License-Identifier: MIT
/* A move of lines made on trees, without a rebase (movefast.h). */
#include "ops/movefast.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "base/catfile.h"
#include "base/config.h"
#include "base/util.h"
#include "base/gitver.h"
#include "base/spawn.h"
#include "base/testpoint.h"
#include "change/snapshot.h"
#include "change/treebuild.h"
#include "shared/commit.h"
#include "shared/message.h"
#include "shared/opstate.h"
#include "shared/rebase.h"
#include "shared/treeedit.h"

#define NOT_EXPECTED "the tip would not be what the move should make"

/*
 * Its state, in $GIT_DIR/carve with the op "move", from the files checked
 * until the branch moved:
 *
 *   tip        HEAD before it
 *   how        out, drop or edit
 *   fast       the new tip
 *   fastpaths  the files it changes, one per line
 */

/* What a commit object says, for writing it again. */
struct cmeta {
	struct strbuf raw;
	char *tree, *parent;
	char *aname, *amail, *adate;
	const char *msg;
	bool plain; /* one parent at most, no encoding: commit-tree makes it */
};

static void cmeta_release(struct cmeta *c)
{
	sb_release(&c->raw);
	free(c->tree);
	free(c->parent);
	free(c->aname);
	free(c->amail);
	free(c->adate);
	memset(c, 0, sizeof(*c));
}

static int cmeta_read(struct repo *r, const char *oid, struct cmeta *c)
{
	const char *p, *end;
	int parents = 0;
	char type[16];

	memset(c, 0, sizeof(*c));
	c->plain = true;
	if (repo_cat(r, oid, &c->raw, type) || strcmp(type, "commit"))
		return repo_err(r, "cannot read commit %s", oid);
	p = c->raw.buf;
	end = c->raw.buf + c->raw.len;
	while (p < end && *p != '\n') {
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		size_t len = nl ? (size_t)(nl - p) : (size_t)(end - p);

		if (mem_starts_with(p, len, "tree ")) {
			c->tree = xstrndup(p + 5, len - 5);
		} else if (mem_starts_with(p, len, "parent ")) {
			if (!parents++)
				c->parent = xstrndup(p + 7, len - 7);
		} else if (mem_starts_with(p, len, "author ")) {
			const char *lt = memchr(p, '<', len);
			const char *gt = lt ? memchr(lt, '>', len -
						      (size_t)(lt - p)) :
					      NULL;

			if (!lt || !gt || lt == p + 7 || gt + 2 > p + len) {
				c->plain = false;
			} else {
				c->aname = xstrndup(p + 7,
						    (size_t)(lt - 1 - (p + 7)));
				c->amail = xstrndup(lt + 1,
						    (size_t)(gt - lt - 1));
				c->adate = xstrndup(gt + 2,
						    len - (size_t)(gt + 2 - p));
			}
		} else if (mem_starts_with(p, len, "encoding ")) {
			c->plain = false;
		}
		p = nl ? nl + 1 : end;
		/* a signature and such run on over lines starting with a space */
		while (p < end && *p == ' ') {
			nl = memchr(p, '\n', (size_t)(end - p));
			p = nl ? nl + 1 : end;
		}
	}
	c->msg = p < end ? p + 1 : end;
	if (parents > 1 || !c->tree || !c->aname)
		c->plain = false;
	return 0;
}

/* Commit c again with tree and parent, its author and message kept. */
static int commit_again(struct repo *r, const struct cmeta *c,
			const char *tree, const char *parent,
			struct strbuf *out)
{
	struct strbuf n = STRBUF_INIT, m = STRBUF_INIT, d = STRBUF_INIT;
	struct strbuf e = STRBUF_INIT;
	struct run_opts o = { 0 };
	struct argv a = ARGV_INIT;
	const char *env[4];
	int rc;

	sb_addf(&n, "GIT_AUTHOR_NAME=%s", c->aname);
	sb_addf(&m, "GIT_AUTHOR_EMAIL=%s", c->amail);
	sb_addf(&d, "GIT_AUTHOR_DATE=%s", c->adate);
	env[0] = n.buf;
	env[1] = m.buf;
	env[2] = d.buf;
	env[3] = NULL;
	o.env = env;
	o.in = c->msg;
	o.inlen = strlen(c->msg);
	argv_pushl(&a, "commit-tree", "--no-gpg-sign", tree, NULL);
	if (parent)
		argv_pushl(&a, "-p", parent, NULL);
	argv_pushl(&a, "-F", "-", NULL);
	sb_reset(out);
	rc = run_git(&a, &o, out, &e);
	sb_rtrim(out);
	if (rc)
		rc = git_fail(r, "commit-tree", &e);
	argv_clear(&a);
	sb_release(&n);
	sb_release(&m);
	sb_release(&d);
	sb_release(&e);
	return rc;
}

/*
 * The commits of old..refs/heads/branch replayed onto onto, the new tip
 * in out. Returns 1 on a conflict.
 */
static int replay(struct repo *r, const char *onto, const char *old,
		  const char *branch, struct strbuf *out)
{
	struct strbuf range = STRBUF_INIT, res = STRBUF_INIT,
		      e = STRBUF_INIT, want = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	const char *p;
	int rc;

	sb_addf(&range, "%s..refs/heads/%s", old, branch);
	argv_pushl(&a, "replay", "--onto", onto, range.buf, NULL);
	rc = run_git(&a, NULL, &res, &e);
	if (rc) {
		sb_rtrim(&e);
		repo_err(r, "the later commits do not replay without a "
			    "conflict");
		rc = 1;
		goto out;
	}
	sb_addf(&want, "update refs/heads/%s ", branch);
	p = strstr(sb_str(&res), want.buf);
	if (!p) {
		rc = 1;
		repo_err(r, "git replay did not say where the branch goes");
		goto out;
	}
	p += want.len;
	sb_reset(out);
	sb_add(out, p, strcspn(p, " \n"));
out:
	argv_clear(&a);
	sb_release(&range);
	sb_release(&res);
	sb_release(&e);
	sb_release(&want);
	return rc;
}

/* Commit n of the first parents below tip (0 is tip), into out. */
static int nth_parent(struct repo *r, const char *tip, long n,
		      struct strbuf *out)
{
	struct cmeta c;

	sb_reset(out);
	sb_adds(out, tip);
	while (n-- > 0) {
		if (cmeta_read(r, out->buf, &c))
			return -1;
		if (!c.parent) {
			cmeta_release(&c);
			return repo_err(r, "the series is shorter than it was");
		}
		sb_reset(out);
		sb_adds(out, c.parent);
		cmeta_release(&c);
	}
	return 0;
}

static bool is_empty_commit(struct repo *r, const struct cmeta *c)
{
	struct cmeta p;
	bool empty;

	if (!c->parent)
		return false;
	if (cmeta_read(r, c->parent, &p))
		return false;
	empty = !strcmp(p.tree, c->tree);
	cmeta_release(&p);
	return empty;
}

/*
 * Whether one of the n commits from new down is empty where its old one
 * from old down is not, as the rebase would leave it out.
 */
static int emptied(struct repo *r, const char *new, const char *old, long n)
{
	struct strbuf a = STRBUF_INIT, b = STRBUF_INIT;
	int rc = 0;

	sb_adds(&a, new);
	sb_adds(&b, old);
	while (n-- > 0 && !rc) {
		struct cmeta cn = { 0 }, co = { 0 };

		if (cmeta_read(r, a.buf, &cn) || cmeta_read(r, b.buf, &co)) {
			cmeta_release(&cn);
			cmeta_release(&co);
			rc = -1;
			break;
		}
		if (is_empty_commit(r, &cn) && !is_empty_commit(r, &co)) {
			repo_err(r, "a commit would be left empty");
			rc = 1;
		}
		sb_reset(&a);
		sb_adds(&a, cn.parent ? cn.parent : "");
		sb_reset(&b);
		sb_adds(&b, co.parent ? co.parent : "");
		cmeta_release(&cn);
		cmeta_release(&co);
		if (!a.len || !b.len)
			break;
	}
	sb_release(&a);
	sb_release(&b);
	return rc;
}

/* Whether the move writes its files in the work tree (drop, edit). */
static bool to_worktree(enum move_how how)
{
	return how == MOVE_DROP || how == MOVE_EDIT;
}

/*
 * Whether the files are as HEAD has them, staged and in the work tree
 * (drop, edit), or staged only (out), one git status.
 */
static int files_clean(struct repo *r, const struct move_fast *f)
{
	struct strbuf out = STRBUF_INIT, e = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	const char *p, *end;
	int rc = 0;
	size_t i;

	argv_pushl(&a, "--no-optional-locks", "--literal-pathspecs", "status",
		   "--porcelain=v1", "-z", "--untracked-files=no",
		   "--no-renames", "--", NULL);
	for (i = 0; i < f->npaths; i++)
		argv_push(&a, f->paths[i]);
	if (run_git(&a, NULL, &out, &e)) {
		rc = git_fail(r, "status", &e);
		goto out;
	}
	for (p = out.buf, end = out.buf + out.len; p && p < end;) {
		if (p[0] != ' ' || to_worktree(f->how)) {
			repo_err(r, "your changes touch the files");
			rc = 1;
			break;
		}
		p = memchr(p, '\0', (size_t)(end - p));
		p = p ? p + 1 : NULL;
	}
out:
	argv_clear(&a);
	sb_release(&out);
	sb_release(&e);
	return rc;
}

/*
 * The index before the restore into pre, when it is the one undo found
 * the tree of (by stamp). Otherwise pre stays empty.
 */
static void index_before(struct repo *r, struct index_copy *pre)
{
	char *stamp;

	if (!r->undo_tree || !r->undo_stamp || index_save(r, pre))
		return;
	stamp = index_stamp_of(pre->data.buf, pre->data.len);
	if (!stamp || strcmp(stamp, r->undo_stamp))
		index_copy_release(pre);
	free(stamp);
}

/*
 * The HEAD and index the move made, for its undo entry: the index's tree
 * from undo's tree before it and the entries the restore changed, so undo
 * runs no git write-tree (45 ms on a kernel tree).
 */
static void note_made(struct repo *r, const struct index_copy *pre,
		      const char *new_tip)
{
	struct index_copy post = INDEX_COPY_INIT;
	char *tree;

	if (!pre->exists || index_save(r, &post))
		return;
	tree = index_tree_from(r, r->undo_tree, pre, &post);
	if (tree && test_flag("check-index-tree")) {
		char *want = git_line(r, "write-tree", NULL);

		if (!want || strcmp(want, tree))
			repo_warn(r, "check-index-tree: %s, not %s\n",
				  want ? want : "none", tree);
		free(want);
	}
	if (tree) {
		free(r->op_head);
		free(r->op_index);
		free(r->op_stamp);
		r->op_head = xstrdup(new_tip);
		r->op_index = tree;
		r->op_stamp = index_stamp_of(post.data.buf, post.data.len);
	}
	index_copy_release(&post);
}

/*
 * Lines out of the commit, into the work tree or gone with it, or (edit)
 * the commit's lines as you edited them, in the work tree too.
 */
static int move_out(struct repo *r, const struct move_fast *f,
		    const char *branch, const struct cmeta *c,
		    const struct cmeta *tip, struct strbuf *new_tip)
{
	struct strbuf nc = STRBUF_INIT, paths = STRBUF_INIT, e = STRBUF_INIT,
		      src = STRBUF_INIT;
	struct index_copy pre = INDEX_COPY_INIT;
	struct tree_job jobs[2] = { 0 };
	struct argv a = ARGV_INIT;
	struct cmeta t = { 0 };
	size_t i;
	int rc;

	/* the commit without the lines, and the tip as it is to be */
	jobs[0].tree = c->tree;
	jobs[1].tree = tip->tree;
	for (i = 0; i < 2; i++) {
		jobs[i].patch = f->how == MOVE_EDIT ? f->add : f->rem;
		jobs[i].len = f->how == MOVE_EDIT ? f->addlen : f->remlen;
		jobs[i].reverse = f->how != MOVE_EDIT;
		jobs[i].paths = f->paths;
		jobs[i].npaths = f->npaths;
	}
	rc = trees_apply(r, jobs, 2);
	if (rc)
		goto out;
	rc = commit_again(r, c, jobs[0].out, c->parent, &nc);
	if (!rc)
		rc = replay(r, nc.buf, f->commit, branch, new_tip);
	if (!rc)
		rc = emptied(r, new_tip->buf, f->head, f->dc + 1);
	if (!rc && (rc = cmeta_read(r, new_tip->buf, &t)) == 0 &&
	    strcmp(t.tree, jobs[1].out)) {
		repo_err(r, NOT_EXPECTED);
		rc = 1;
	}
	if (!rc)
		rc = files_clean(r, f);
	if (rc)
		goto out;
	/*
	 * From here on the state says how to finish or undo it: the files
	 * are clean, so putting them back as HEAD has them loses nothing.
	 */
	for (i = 0; i < f->npaths; i++) {
		sb_adds(&paths, f->paths[i]);
		sb_addch(&paths, '\n');
	}
	rc = -1;
	if (state_str_set(r, "op", "move") || state_str_set(r, "tip", f->head) ||
	    state_str_set(r, "how", f->how == MOVE_DROP ? "drop" :
				    f->how == MOVE_EDIT ? "edit" :
							  "out") ||
	    state_write(r, "fastpaths", paths.buf, paths.len) ||
	    state_str_set(r, "fast", new_tip->buf)) {
		state_remove(r);
		goto out;
	}
	test_point("move:fast-state");
	/*
	 * Only the files of the move differ between the tips, as the tree
	 * check made sure, and they are clean: restore them from the new
	 * tip, staged, and for a drop or an edit in the work tree too. A git
	 * read-tree
	 * of both tips would walk both trees whole.
	 */
	index_before(r, &pre);
	sb_addf(&src, "--source=%s", new_tip->buf);
	argv_pushl(&a, "--literal-pathspecs", "restore", src.buf, "--staged",
		   NULL);
	if (to_worktree(f->how))
		argv_push(&a, "--worktree");
	argv_push(&a, "--");
	for (i = 0; i < f->npaths; i++)
		argv_push(&a, f->paths[i]);
	if (run_git(&a, NULL, NULL, &e)) {
		git_fail(r, "restore", &e);
		goto undo;
	}
	test_point("move:fast-index");
	if (git_quiet(r, "update-ref", "-m", "carve: move", "HEAD",
		      new_tip->buf, f->head, NULL)) {
		rc = -1;
		goto undo;
	}
	test_point("move:fast-ref");
	state_remove(r);
	note_made(r, &pre, new_tip->buf);
	rc = 0;
	goto out;
undo:
	{
		char *err = xstrdup(sb_str(&r->err));
		bool done;

		if (move_fast_recover(r, &done))
			rc = -1;
		sb_reset(&r->err);
		sb_adds(&r->err, err);
		free(err);
	}
out:
	for (i = 0; i < 2; i++)
		free(jobs[i].out);
	index_copy_release(&pre);
	cmeta_release(&t);
	argv_clear(&a);
	sb_release(&nc);
	sb_release(&paths);
	sb_release(&e);
	sb_release(&src);
	return rc;
}

/*
 * Lines into another commit. Into an older one, it gets them and the
 * commits after it are replayed: the one they came from no longer adds
 * them. Into a newer one, they leave the commit they are in, the commits
 * up to the newer one are replayed without them, and from the newer one
 * on every tree is as it was. The tip's tree stays.
 */
static int move_into(struct repo *r, const struct move_fast *f,
		     const char *branch, const struct cmeta *c,
		     const struct cmeta *tip, struct strbuf *new_tip)
{
	struct strbuf nc = STRBUF_INIT, mid = STRBUF_INIT,
		      below = STRBUF_INIT;
	struct cmeta d = { 0 }, t = { 0 };
	struct tree_job job = { 0 };
	bool older = f->dd > f->dc;
	int rc;

	rc = cmeta_read(r, f->dest, &d);
	if (!rc && !d.plain) {
		repo_err(r, "the commit is not a plain one");
		rc = 1;
	}
	if (rc)
		goto out;
	job.tree = older ? d.tree : c->tree;
	job.patch = older ? f->add : f->rem;
	job.len = older ? f->addlen : f->remlen;
	job.reverse = !older;
	job.paths = f->paths;
	job.npaths = f->npaths;
	rc = trees_apply(r, &job, 1);
	if (rc)
		goto out;
	if (older) {
		rc = commit_again(r, &d, job.out, d.parent, &nc);
		if (!rc)
			rc = replay(r, nc.buf, f->dest, branch, new_tip);
		if (!rc)
			rc = emptied(r, new_tip->buf, f->head, f->dd + 1);
	} else {
		rc = commit_again(r, c, job.out, c->parent, &nc);
		if (!rc)
			rc = replay(r, nc.buf, f->commit, branch, &mid);
		/* the newer commit on the replayed one before it */
		if (!rc)
			rc = nth_parent(r, mid.buf, f->dd + 1, &below);
		if (!rc)
			rc = commit_again(r, &d, d.tree, below.buf, &nc);
		if (!rc)
			rc = replay(r, nc.buf, f->dest, branch, new_tip);
		if (!rc)
			rc = emptied(r, new_tip->buf, f->head, f->dc + 1);
	}
	if (!rc && (rc = cmeta_read(r, new_tip->buf, &t)) == 0 &&
	    strcmp(t.tree, tip->tree)) {
		repo_err(r, NOT_EXPECTED);
		rc = 1;
	}
	/* the tip's tree is the same: no file changes, only the branch */
	if (!rc && git_quiet(r, "update-ref", "-m", "carve: move", "HEAD",
			     new_tip->buf, f->head, NULL))
		rc = -1;
out:
	free(job.out);
	cmeta_release(&d);
	cmeta_release(&t);
	sb_release(&nc);
	sb_release(&mid);
	sb_release(&below);
	return rc;
}

/* Whether git commit would run a hook of yours on the message. */
static bool commit_hooks(struct repo *r)
{
	static const char *const hooks[] = {
		"hooks/pre-commit", "hooks/prepare-commit-msg",
		"hooks/commit-msg", "hooks/post-commit",
	};
	size_t i;

	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++) {
		const char *path = repo_git_path(r, hooks[i]);

		if (path && !access(path, X_OK))
			return true;
	}
	return false;
}

/*
 * Whether a message made here is what git commit would make: git commit
 * does more with hooks of yours, commit.cleanup, an encoding or a comment
 * character of its choice, and the rebase does it then.
 */
static bool commit_as_git(struct repo *r)
{
	const char *cc = repo_config(r, "core.commentChar");

	return !commit_hooks(r) && !repo_config(r, "commit.cleanup") &&
	       !repo_config(r, "i18n.commitEncoding") &&
	       !repo_config(r, "core.commentString") &&
	       !(cc && !strcmp(cc, "auto"));
}

/* A new commit of yours with tree, parent and msg, as git commit makes it. */
static int commit_with(struct repo *r, const char *tree, const char *parent,
		       const char *msg, struct strbuf *out)
{
	sb_reset(out);
	if (git_in(r, msg, strlen(msg), out, "commit-tree", "--no-gpg-sign",
		   tree, "-p", parent, NULL))
		return -1;
	sb_rtrim(out);
	return 0;
}

/*
 * The commits of old..branch, depth of them, replayed onto onto, as
 * replay. With none (old is the tip) the tip is onto.
 */
static int replay_above(struct repo *r, const char *onto, const char *old,
			long depth, const char *branch, struct strbuf *out)
{
	if (depth > 0)
		return replay(r, onto, old, branch, out);
	sb_reset(out);
	sb_adds(out, onto);
	return 0;
}

/*
 * Lines into a new commit right after dest. dest older than the commit:
 * the new commit is dest's tree with them, and the commits after it are
 * replayed, so the commit they came from no longer adds them. Else they
 * leave the commit, the commits up to dest are replayed without them,
 * and the new commit after dest gets dest's old tree back, so from there
 * on every tree is as it was. The tip's tree stays. With the editor the
 * commits are made and checked first and the message asked for after,
 * so that the editor never opens for a move the rebase then does.
 */
static int move_new(struct repo *r, const struct move_fast *f,
		    const char *branch, const struct cmeta *c,
		    const struct cmeta *tip, struct strbuf *new_tip)
{
	struct strbuf nc = STRBUF_INIT, mid = STRBUF_INIT, base = STRBUF_INIT,
		      n = STRBUF_INIT, msg = STRBUF_INIT;
	struct cmeta d = { 0 }, b = { 0 }, t = { 0 };
	struct tree_job job = { 0 };
	bool older = f->dd > f->dc;
	const char *ntree;
	int rc;

	rc = cmeta_read(r, f->dest, &d);
	if (rc)
		goto out;
	job.tree = older ? d.tree : c->tree;
	job.patch = older ? f->add : f->rem;
	job.len = older ? f->addlen : f->remlen;
	job.reverse = !older;
	job.paths = f->paths;
	job.npaths = f->npaths;
	rc = trees_apply(r, &job, 1);
	if (rc)
		goto out;
	if (older) {
		sb_adds(&base, f->dest);
		ntree = job.out;
	} else {
		rc = commit_again(r, c, job.out, c->parent, &nc);
		/*
		 * dest, replayed without the lines. git replay names no
		 * commit below the branch's tip, so it replays all of them
		 * and dest is the one so far down. Right after the commit
		 * itself nothing is replayed, and nothing above it can
		 * conflict on its way.
		 */
		if (!rc && f->dd == f->dc) {
			sb_adds(&base, nc.buf);
		} else if (!rc) {
			rc = replay_above(r, nc.buf, f->commit, f->dc, branch,
					  &mid);
			if (!rc)
				rc = nth_parent(r, mid.buf, f->dd, &base);
		}
		if (!rc)
			rc = emptied(r, base.buf, f->dest, f->dc - f->dd + 1);
		ntree = d.tree;
	}
	/* the new commit must have something */
	if (!rc && (rc = cmeta_read(r, base.buf, &b)) == 0 &&
	    !strcmp(b.tree, ntree))
		rc = 1;
	if (!rc && !f->editor && f->message(r, f->ctx, &msg))
		rc = -1;
	while (!rc) {
		rc = commit_with(r, ntree, base.buf,
				 msg.len ? msg.buf : "carve", &n);
		if (!rc)
			rc = replay_above(r, n.buf, f->dest, f->dd, branch,
					  new_tip);
		if (!rc)
			rc = emptied(r, new_tip->buf, f->head, f->dd);
		cmeta_release(&t);
		if (!rc && (rc = cmeta_read(r, new_tip->buf, &t)) == 0 &&
		    strcmp(t.tree, tip->tree)) {
			repo_err(r, NOT_EXPECTED);
			rc = 1;
		}
		if (rc || msg.len)
			break;
		/* all checked: now the message, and the commits again */
		if (f->message(r, f->ctx, &msg))
			rc = -1;
	}
	/* the tip's tree is the same: no file changes, only the branch */
	if (!rc && git_quiet(r, "update-ref", "-m", "carve: move", "HEAD",
			     new_tip->buf, f->head, NULL))
		rc = -1;
out:
	free(job.out);
	cmeta_release(&d);
	cmeta_release(&b);
	cmeta_release(&t);
	sb_release(&nc);
	sb_release(&mid);
	sb_release(&base);
	sb_release(&n);
	sb_release(&msg);
	return rc;
}

/*
 * Whether something follows rewritten commits: a post-rewrite hook, or
 * notes copied to them (notes.rewriteRef). git rebase serves both and git
 * replay neither, so the rebase does the move then.
 */
static bool rewrites_followed(struct repo *r)
{
	const char *hook = repo_git_path(r, "hooks/post-rewrite");

	return (hook && !access(hook, X_OK)) ||
	       repo_config(r, "notes.rewriteRef") ||
	       getenv("GIT_NOTES_REWRITE_REF");
}

/*
 * The branch HEAD is on when a change of the series can go without a
 * rebase, else NULL.
 */
static char *fast_branch(struct repo *r)
{
	bool known;

	if (test_flag("no-fast-move") || !git_at_least(r, 2, 44) ||
	    repo_config_bool(r, "commit.gpgsign", false) ||
	    rewrites_followed(r) || rebase_in_progress(r) ||
	    op_in_progress(r))
		return NULL;
	return repo_head_branch(r, &known);
}

int move_fast(struct repo *r, const struct move_fast *f)
{
	struct strbuf new_tip = STRBUF_INIT;
	struct cmeta c = { 0 }, tip = { 0 };
	char *branch = NULL;
	int rc = 1;

	if (!f->npaths)
		goto out;
	branch = fast_branch(r);
	if (!branch)
		goto out;
	if (cmeta_read(r, f->commit, &c) || cmeta_read(r, f->head, &tip)) {
		rc = -1;
		goto out;
	}
	if (!c.plain)
		goto out;
	if (f->how == MOVE_NEW && !commit_as_git(r))
		rc = 1;
	else if (f->how == MOVE_NEW)
		rc = move_new(r, f, branch, &c, &tip, &new_tip);
	else if (f->how == MOVE_INTO)
		rc = move_into(r, f, branch, &c, &tip, &new_tip);
	else
		rc = move_out(r, f, branch, &c, &tip, &new_tip);
out:
	if (rc > 0)
		sb_reset(&r->err);
	free(branch);
	cmeta_release(&c);
	cmeta_release(&tip);
	sb_release(&new_tip);
	return rc;
}

/* How many first parents below tip commit is (0 for tip), 1 if none. */
static int parents_to(struct repo *r, const char *tip, const char *commit,
		      long *n)
{
	struct strbuf at = STRBUF_INIT;
	int rc = 0;

	*n = 0;
	sb_adds(&at, tip);
	while (strcmp(at.buf, commit)) {
		struct cmeta c;

		if (cmeta_read(r, at.buf, &c)) {
			rc = -1;
			break;
		}
		sb_reset(&at);
		sb_adds(&at, c.parent ? c.parent : "");
		cmeta_release(&c);
		if (!at.len) {
			rc = 1;
			break;
		}
		(*n)++;
	}
	sb_release(&at);
	return rc;
}

int fixup_fast(struct repo *r, const char *head, const char *target,
	       const char *tree, const char *want, struct strbuf *new_tip)
{
	struct cmeta c = { 0 }, t = { 0 };
	struct strbuf nc = STRBUF_INIT;
	char *branch = fast_branch(r);
	long depth;
	int rc = 1;

	if (!branch)
		goto out;
	rc = parents_to(r, head, target, &depth);
	if (!rc)
		rc = cmeta_read(r, target, &c);
	if (rc)
		goto out;
	if (!c.plain) {
		rc = 1;
		goto out;
	}
	rc = commit_again(r, &c, tree, c.parent, &nc);
	if (!rc)
		rc = replay(r, nc.buf, target, branch, new_tip);
	if (!rc)
		rc = emptied(r, new_tip->buf, head, depth + 1);
	if (!rc && (rc = cmeta_read(r, new_tip->buf, &t)) == 0 &&
	    strcmp(t.tree, want)) {
		repo_err(r, NOT_EXPECTED);
		rc = 1;
	}
out:
	if (rc > 0)
		sb_reset(&r->err);
	free(branch);
	cmeta_release(&c);
	cmeta_release(&t);
	sb_release(&nc);
	return rc;
}

/*
 * The message of a reword as git commit makes it, into out: msg, or old
 * in the editor when msg is NULL or empty.
 */
static int reword_message(struct repo *r, const char *msg, const char *old,
			  struct strbuf *out)
{
	const char *text = msg && *msg ? msg : old;
	struct strbuf signed_off = STRBUF_INIT;
	int rc = 0;

	if (config_signoff(r))
		rc = add_signoff(r, text, &signed_off);
	if (!rc && signed_off.len)
		text = signed_off.buf;
	if (!rc && msg && *msg)
		message_cleanup(text, 0, out);
	else if (!rc)
		rc = commit_edit(r, text, signed_off.len > 0, out);
	if (!rc && !out->len)
		rc = repo_err(r, EMPTY_MESSAGE);
	sb_release(&signed_off);
	return rc;
}

int reword_fast(struct repo *r, const char *head, const char *commit,
		const char *msg)
{
	struct strbuf text = STRBUF_INIT, nc = STRBUF_INIT,
		      new_tip = STRBUF_INIT;
	struct cmeta c = { 0 }, tip = { 0 }, t = { 0 };
	char *branch = NULL;
	int rc = 1;

	if (!commit_as_git(r))
		goto out;
	branch = fast_branch(r);
	if (!branch)
		goto out;
	if (cmeta_read(r, commit, &c) || cmeta_read(r, head, &tip)) {
		rc = -1;
		goto out;
	}
	if (!c.plain)
		goto out;
	rc = reword_message(r, msg, c.msg, &text);
	if (rc)
		goto out;
	c.msg = sb_str(&text);
	rc = commit_again(r, &c, c.tree, c.parent, &nc);
	if (!rc)
		rc = replay(r, nc.buf, commit, branch, &new_tip);
	/* the trees stay, the tip's too */
	if (!rc && (rc = cmeta_read(r, new_tip.buf, &t)) == 0 &&
	    strcmp(t.tree, tip.tree)) {
		repo_err(r, NOT_EXPECTED);
		rc = 1;
	}
	if (!rc && git_quiet(r, "update-ref", "-m", "carve: reword", "HEAD",
			     new_tip.buf, head, NULL))
		rc = -1;
out:
	if (rc > 0)
		sb_reset(&r->err);
	free(branch);
	cmeta_release(&c);
	cmeta_release(&tip);
	cmeta_release(&t);
	sb_release(&text);
	sb_release(&nc);
	sb_release(&new_tip);
	return rc;
}

bool move_fast_pending(struct repo *r)
{
	char *fast = state_str(r, "fast");
	bool res = fast && *fast;

	free(fast);
	return res;
}

int move_fast_recover(struct repo *r, bool *done)
{
	char *fast = state_str(r, "fast"), *tip = state_str(r, "tip"),
	     *how = state_str(r, "how"), *head = repo_rev(r, "HEAD");
	struct strbuf paths = STRBUF_INIT, src = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	const char *p, *end, *l;
	size_t len;
	int rc = 0;

	*done = head && fast && !strcmp(head, fast);
	if (!*done && head && tip && !strcmp(head, tip) &&
	    !state_read(r, "fastpaths", &paths)) {
		/* the files as HEAD has them, checked clean before */
		sb_addf(&src, "--source=%s", tip);
		argv_pushl(&a, "--literal-pathspecs", "restore", src.buf,
			   "--staged", NULL);
		if (how && (!strcmp(how, "drop") || !strcmp(how, "edit")))
			argv_push(&a, "--worktree");
		argv_push(&a, "--");
		p = paths.buf;
		end = paths.buf + paths.len;
		while ((l = next_line(&p, end, &len))) {
			char *one = xstrndup(l, len);

			if (len)
				argv_push(&a, one);
			free(one);
		}
		rc = git_argv(r, &a, NULL, NULL);
	}
	if (!rc)
		state_remove(r);
	free(fast);
	free(tip);
	free(how);
	free(head);
	argv_clear(&a);
	sb_release(&paths);
	sb_release(&src);
	return rc;
}
