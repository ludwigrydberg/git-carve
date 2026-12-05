// SPDX-License-Identifier: MIT
/* Patches applied to trees, without the index or the work tree (treeedit.h). */
#include "shared/treeedit.h"

#include <errno.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "base/catfile.h"
#include "base/spawn.h"

#define NOT_SIMPLE_MSG "the change is not one for a tree alone (%s)"

/* Says why the change is not one for trees alone, and returns 1. */
static int not_simple(struct repo *r, const char *what)
{
	repo_err(r, NOT_SIMPLE_MSG, what);
	return 1;
}

/* An entry of a tree object. */
struct tentry {
	char *mode, *name, *oid;
};

struct tentries {
	struct tentry *v;
	size_t n, alloc;
};

/* A path of a job as it is to be: oid NULL when it is gone. */
struct change {
	const char *path;
	char mode[8];
	char *oid;
};

static void entries_free(struct tentries *e)
{
	size_t i;

	for (i = 0; i < e->n; i++) {
		free(e->v[i].mode);
		free(e->v[i].name);
		free(e->v[i].oid);
	}
	free(e->v);
	memset(e, 0, sizeof(*e));
}

static void entries_add(struct tentries *e, const char *mode, const char *name,
			size_t nlen, const char *oid)
{
	if (e->n == e->alloc) {
		e->alloc = e->alloc ? 2 * e->alloc : 16;
		e->v = xrealloc(e->v, e->alloc * sizeof(*e->v));
	}
	e->v[e->n].mode = xstrdup(mode);
	e->v[e->n].name = xstrndup(name, nlen);
	e->v[e->n].oid = xstrdup(oid);
	e->n++;
}

/* The entries of tree oid, from the cat-file running alongside. */
static int read_entries(struct repo *r, const char *oid, struct tentries *e)
{
	static const char hex[] = "0123456789abcdef";
	size_t raw = strlen(oid) / 2, i;
	struct strbuf obj = STRBUF_INIT;
	char type[16], hexid[65];
	const char *p, *end;
	int rc = -1;

	if (repo_cat(r, oid, &obj, type) || strcmp(type, "tree") ||
	    raw > 32) {
		repo_err(r, "cannot read tree %s", oid);
		goto out;
	}
	p = obj.buf;
	end = obj.buf + obj.len;
	while (p < end) {
		const char *sp = memchr(p, ' ', (size_t)(end - p)), *nul;
		char mode[8];

		nul = sp ? memchr(sp, '\0', (size_t)(end - sp)) : NULL;
		if (!sp || !nul || sp - p >= (long)sizeof(mode) ||
		    (size_t)(end - nul - 1) < raw) {
			repo_err(r, "tree %s is not well-formed", oid);
			goto out;
		}
		memcpy(mode, p, (size_t)(sp - p));
		mode[sp - p] = '\0';
		for (i = 0; i < raw; i++) {
			unsigned char c = (unsigned char)nul[1 + i];

			hexid[2 * i] = hex[c >> 4];
			hexid[2 * i + 1] = hex[c & 15];
		}
		hexid[2 * raw] = '\0';
		entries_add(e, mode, sp + 1, (size_t)(nul - sp - 1), hexid);
		p = nul + 1 + raw;
	}
	rc = 0;
out:
	sb_release(&obj);
	return rc;
}

static struct tentry *entry_find(struct tentries *e, const char *name,
				 size_t len)
{
	size_t i;

	for (i = 0; i < e->n; i++)
		if (strlen(e->v[i].name) == len &&
		    !memcmp(e->v[i].name, name, len))
			return &e->v[i];
	return NULL;
}

static void entry_drop(struct tentries *e, struct tentry *t)
{
	free(t->mode);
	free(t->name);
	free(t->oid);
	*t = e->v[--e->n];
}

/*
 * The mode and blob of path in tree, or *found false when there is none.
 * Returns 1 for a link, a submodule or a folder there.
 */
static int tree_lookup(struct repo *r, const char *tree, const char *path,
		       char *mode, struct strbuf *oid, bool *found)
{
	struct tentries e = { 0 };
	char *cur = xstrdup(tree);
	const char *p = path;
	int rc = 0;

	*found = false;
	for (;;) {
		const char *slash = strchr(p, '/');
		size_t len = slash ? (size_t)(slash - p) : strlen(p);
		struct tentry *t;

		entries_free(&e);
		if (read_entries(r, cur, &e)) {
			rc = -1;
			break;
		}
		t = entry_find(&e, p, len);
		if (!t)
			break;
		if (slash) {
			if (strcmp(t->mode, "40000"))
				break;
			free(cur);
			cur = xstrdup(t->oid);
			p = slash + 1;
			continue;
		}
		if (strcmp(t->mode, "100644") && strcmp(t->mode, "100755")) {
			rc = not_simple(r, path);
			break;
		}
		strcpy(mode, t->mode);
		sb_reset(oid);
		sb_adds(oid, t->oid);
		*found = true;
		break;
	}
	entries_free(&e);
	free(cur);
	return rc;
}

static int mkdirs_for(const char *file)
{
	char *d = xstrdup(file), *s;
	int rc = 0;

	for (s = strchr(d + 1, '/'); s && !rc; s = strchr(s + 1, '/')) {
		*s = '\0';
		if (mkdir(d, 0700) && errno != EEXIST)
			rc = -1;
		*s = '/';
	}
	free(d);
	return rc;
}

/* path and all in it gone, as far as it goes */
static void rm_tree(const char *path)
{
	struct strbuf sub = STRBUF_INIT;
	struct dirent *de;
	struct stat st;
	DIR *d;

	if (lstat(path, &st))
		return;
	if (!S_ISDIR(st.st_mode)) {
		unlink(path);
		return;
	}
	d = opendir(path);
	while (d && (de = readdir(d))) {
		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
			continue;
		sb_reset(&sub);
		sb_addf(&sub, "%s/%s", path, de->d_name);
		rm_tree(sub.buf);
	}
	if (d)
		closedir(d);
	rmdir(path);
	sb_release(&sub);
}

/*
 * The patch of job k with its paths under j<k>/, into out, and the mode of
 * each new file. Refuses what git apply cannot do in a plain folder the
 * same way it does to the index: renames, copies, modes, binaries, links.
 */
static int rewrite_patch(struct repo *r, const struct tree_job *j, size_t k,
			 struct strbuf *out, char (*newmode)[8])
{
	const char *pos = j->patch, *end = j->patch + j->len, *l;
	static const char *const refused[] = {
		"rename ",  "copy ",	  "old mode ", "new mode ",
		"similarity ", "dissimilarity ", "Binary files ",
		"GIT binary patch", "diff --git \"", "--- \"", "+++ \"",
	};
	size_t len, i, cur = 0;
	bool in_hunk = false;

	while ((l = next_line(&pos, end, &len))) {
		if (len >= 11 && !memcmp(l, "diff --git ", 11))
			in_hunk = false;
		if (len >= 2 && !memcmp(l, "@@", 2))
			in_hunk = true;
		if (in_hunk) {
			sb_add(out, l, len);
			sb_addch(out, '\n');
			continue;
		}
		for (i = 0; i < sizeof(refused) / sizeof(*refused); i++)
			if (mem_starts_with(l, len, refused[i]))
				return not_simple(r, refused[i]);
		if (mem_starts_with(l, len, "diff --git a/")) {
			size_t rest = len - 13, lp = (rest - 3) / 2;
			const char *p = l + 13;

			if (rest < 5 || (rest - 3) % 2 ||
			    memcmp(p + lp, " b/", 3) ||
			    memcmp(p, p + lp + 3, lp))
				return not_simple(r, "its paths differ");
			for (cur = 0; cur < j->npaths; cur++)
				if (strlen(j->paths[cur]) == lp &&
				    !memcmp(j->paths[cur], p, lp))
					break;
			if (cur == j->npaths)
				return not_simple(r, "a path not asked for");
			sb_addf(out, "diff --git a/j%zu/%.*s b/j%zu/%.*s\n", k,
				(int)lp, p, k, (int)lp, p);
		} else if (mem_starts_with(l, len, "--- a/") ||
			   mem_starts_with(l, len, "+++ b/")) {
			sb_add(out, l, 6);
			sb_addf(out, "j%zu/", k);
			sb_add(out, l + 6, len - 6);
			sb_addch(out, '\n');
		} else if (mem_starts_with(l, len, "new file mode ") ||
			   mem_starts_with(l, len, "deleted file mode ")) {
			const char *m = memchr(l, ' ', len);

			m = memchr(m + 1, ' ', len - (size_t)(m + 1 - l));
			m = memchr(m + 1, ' ', len - (size_t)(m + 1 - l)) + 1;
			if (len - (size_t)(m - l) != 6 ||
			    (memcmp(m, "100644", 6) && memcmp(m, "100755", 6)))
				return not_simple(r, "a link or a submodule");
			if (*l == 'n') {
				memcpy(newmode[cur], m, 6);
				newmode[cur][6] = '\0';
			}
			sb_add(out, l, len);
			sb_addch(out, '\n');
		} else {
			sb_add(out, l, len);
			sb_addch(out, '\n');
		}
	}
	return 0;
}

/* mktree --batch running for one build. */
struct mktree {
	pid_t pid;
	int in, out;
};

static int write_fd(int fd, const char *p, size_t n)
{
	while (n) {
		ssize_t w = write(fd, p, n);

		if (w < 0 && errno == EINTR)
			continue;
		if (w <= 0)
			return -1;
		p += w;
		n -= (size_t)w;
	}
	return 0;
}

/* The tree of entries e, made by mktree, into oid. */
static int mktree_one(struct repo *r, struct mktree *mk,
		      const struct tentries *e, struct strbuf *oid)
{
	struct strbuf in = STRBUF_INIT;
	int rc = 0;
	size_t i;
	char c;

	for (i = 0; i < e->n; i++) {
		const char *m = e->v[i].mode;
		const char *type = !strcmp(m, "40000")	? "tree" :
				   !strcmp(m, "160000") ? "commit" :
							  "blob";

		sb_addf(&in, "%s %s %s\t%s", m, type, e->v[i].oid,
			e->v[i].name);
		sb_addch(&in, '\0');
	}
	sb_addch(&in, '\0');
	if (write_fd(mk->in, in.buf, in.len))
		rc = repo_err(r, "git mktree went away");
	sb_reset(oid);
	while (!rc) {
		ssize_t got = read(mk->out, &c, 1);

		if (got < 0 && errno == EINTR)
			continue;
		if (got <= 0) {
			rc = repo_err(r, "git mktree went away");
			break;
		}
		if (c == '\n')
			break;
		sb_addch(oid, c);
	}
	sb_release(&in);
	return rc;
}

static int cmp_change(const void *a, const void *b)
{
	return strcmp(((const struct change *)a)->path,
		      ((const struct change *)b)->path);
}

/*
 * The tree of oid (NULL for none) with the changes of paths under prefix
 * (plen bytes long, sorted), into out, or out empty when nothing is left
 * in it and it is not the top.
 */
static int build(struct repo *r, struct mktree *mk, const char *oid,
		 struct change *c, size_t n, size_t plen, struct strbuf *out)
{
	struct strbuf sub = STRBUF_INIT;
	struct tentries e = { 0 };
	size_t i = 0;
	int rc = 0;

	if (oid && read_entries(r, oid, &e)) {
		rc = -1;
		goto out;
	}
	while (i < n && !rc) {
		const char *rest = c[i].path + plen;
		const char *slash = strchr(rest, '/');
		size_t len = slash ? (size_t)(slash - rest) : strlen(rest), k;
		struct tentry *t = entry_find(&e, rest, len);

		if (!slash) {
			if (t && !strcmp(t->mode, "40000")) {
				rc = not_simple(r, c[i].path);
				break;
			}
			if (t && !c[i].oid) {
				entry_drop(&e, t);
			} else if (t) {
				free(t->mode);
				free(t->oid);
				t->mode = xstrdup(c[i].mode);
				t->oid = xstrdup(c[i].oid);
			} else if (c[i].oid) {
				entries_add(&e, c[i].mode, rest, len,
					    c[i].oid);
			}
			i++;
			continue;
		}
		/* the paths in this folder, one after another as sorted */
		for (k = i + 1; k < n; k++)
			if (strncmp(c[k].path + plen, rest, len + 1))
				break;
		if (t && strcmp(t->mode, "40000")) {
			rc = not_simple(r, c[i].path);
			break;
		}
		rc = build(r, mk, t ? t->oid : NULL, c + i, k - i,
			   plen + len + 1, &sub);
		if (!rc && !sub.len && t) {
			entry_drop(&e, t);
		} else if (!rc && t) {
			free(t->oid);
			t->oid = xstrdup(sub.buf);
		} else if (!rc && sub.len) {
			entries_add(&e, "40000", rest, len, sub.buf);
		}
		i = k;
	}
	sb_reset(out);
	if (!rc && (e.n || !plen))
		rc = mktree_one(r, mk, &e, out);
out:
	entries_free(&e);
	sb_release(&sub);
	return rc;
}

/*
 * The patches applied in the folder top, the second reversed, by git apply
 * as a plain patch program: no repository is looked for above it. Returns
 * 0, 1 when one does not apply, -1 on errors.
 */
static int apply_in(struct repo *r, const char *top,
		    const struct strbuf patch[2])
{
	const char *slash = strrchr(top, '/');
	struct strbuf env0 = STRBUF_INIT;
	int d, rc = 0;

	sb_addf(&env0, "GIT_CEILING_DIRECTORIES=%.*s", (int)(slash - top),
		top);
	for (d = 0; d < 2 && !rc; d++) {
		const char *env[] = { env0.buf, NULL };
		struct run_opts o = { .in = patch[d].buf,
				      .inlen = patch[d].len,
				      .env = env };
		struct strbuf e = STRBUF_INIT;
		struct argv a = ARGV_INIT;

		if (!patch[d].len)
			continue;
		argv_pushl(&a, "-C", top, "-c", "core.autocrlf=false", "-c",
			   "apply.ignoreWhitespace=no", "apply", "--recount",
			   "--whitespace=nowarn", NULL);
		if (d)
			argv_push(&a, "--reverse");
		argv_push(&a, "-");
		if (run_git(&a, &o, NULL, &e)) {
			sb_rtrim(&e);
			repo_err(r, "the change does not apply to the tree: %s",
				 sb_str(&e));
			rc = 1;
		}
		argv_clear(&a);
		sb_release(&e);
	}
	sb_release(&env0);
	return rc;
}

/*
 * The files of the jobs in the folder top, as git apply left them, stored
 * by one git hash-object, each one's id and mode set in ch. A file git
 * apply removed gets no id. Returns 0, 1 when one is not a plain file, -1
 * on errors.
 */
static int store_files(struct repo *r, const char *top,
		       const struct tree_job *jobs, size_t n,
		       struct change **ch, char (**newmode)[8])
{
	struct strbuf f = STRBUF_INIT, paths = STRBUF_INIT, oids = STRBUF_INIT;
	const char *pos, *line;
	int rc = -1, pass;
	size_t i, k, len;

	/* first the paths, then the ids git gave them in that order */
	for (pass = 0; pass < 2; pass++) {
		for (i = 0; i < n; i++)
			for (k = 0; k < jobs[i].npaths; k++) {
				struct change *c = &ch[i][k];
				struct stat st;

				sb_reset(&f);
				sb_addf(&f, "%s/j%zu/%s", top, i,
					jobs[i].paths[k]);
				if (lstat(f.buf, &st)) {
					free(c->oid);
					c->oid = NULL;
					continue;
				}
				if (!pass && !S_ISREG(st.st_mode)) {
					repo_err(r, NOT_SIMPLE_MSG,
						 jobs[i].paths[k]);
					rc = 1;
					goto out;
				}
				if (!pass) {
					sb_add(&paths, f.buf, f.len);
					sb_addch(&paths, '\n');
					continue;
				}
				line = next_line(&pos, oids.buf + oids.len,
						 &len);
				if (!line || !len) {
					repo_err(r, "git hash-object gave "
						    "too few ids");
					goto out;
				}
				c->oid = xstrndup(line, len);
				if (!*c->mode)
					strcpy(c->mode, *newmode[i][k] ?
								newmode[i][k] :
								"100644");
			}
		if (!pass && paths.len &&
		    git_in(r, paths.buf, paths.len, &oids, "hash-object", "-w",
			   "--no-filters", "--stdin-paths", NULL))
			goto out;
		pos = oids.buf;
	}
	rc = 0;
out:
	sb_release(&f);
	sb_release(&paths);
	return rc;
}

int trees_apply(struct repo *r, struct tree_job *jobs, size_t n)
{
	struct strbuf dir = STRBUF_INIT, f = STRBUF_INIT, blob = STRBUF_INIT,
		      oid = STRBUF_INIT, patch[2] = { STRBUF_INIT, STRBUF_INIT };
	static const char *const mk_argv[] = { "git", "mktree", "-z",
					       "--batch", NULL };
	char(**newmode)[8] = xcalloc(n ? n : 1, sizeof(*newmode));
	struct change **ch = xcalloc(n ? n : 1, sizeof(*ch));
	const char *tmp = getenv("TMPDIR");
	struct mktree mk = { -1, -1, -1 };
	char *top = NULL;
	size_t i, k;
	int rc = -1, d;

	sb_addf(&dir, "%s/carve-tree.XXXXXX", tmp && *tmp ? tmp : "/tmp");
	if (!mkdtemp(dir.buf)) {
		repo_err(r, "cannot make a temporary folder in %s",
			 tmp && *tmp ? tmp : "/tmp");
		goto out;
	}
	top = xstrdup(dir.buf);
	/* the files of each job, as its tree has them */
	for (i = 0; i < n; i++) {
		ch[i] = xcalloc(jobs[i].npaths + 1, sizeof(**ch));
		newmode[i] = xcalloc(jobs[i].npaths + 1, sizeof(*newmode[i]));
		for (k = 0; k < jobs[i].npaths; k++) {
			bool found;
			int lr;

			if (strchr(jobs[i].paths[k], '\n')) {
				rc = not_simple(r, "a newline in a path");
				goto out;
			}
			ch[i][k].path = jobs[i].paths[k];
			lr = tree_lookup(r, jobs[i].tree, jobs[i].paths[k],
					 ch[i][k].mode, &oid, &found);
			if (lr) {
				rc = lr;
				goto out;
			}
			if (!found)
				continue;
			sb_reset(&f);
			sb_addf(&f, "%s/j%zu/%s", top, i, jobs[i].paths[k]);
			sb_reset(&blob);
			if (mkdirs_for(f.buf) || read_blob(r, oid.buf, &blob) ||
			    write_file(f.buf, blob.buf, blob.len)) {
				repo_err(r, "cannot write %s", f.buf);
				goto out;
			}
		}
		d = jobs[i].reverse ? 1 : 0;
		rc = rewrite_patch(r, &jobs[i], i, &patch[d], newmode[i]);
		if (rc)
			goto out;
		rc = -1;
	}
	rc = apply_in(r, top, patch);
	if (rc)
		goto out;
	rc = store_files(r, top, jobs, n, ch, newmode);
	if (rc)
		goto out;
	rc = -1;
	/* the new trees, the folders along the paths made again */
	if (spawn_pipes(mk_argv, &mk.pid, &mk.in, &mk.out)) {
		repo_err(r, "cannot run git mktree");
		goto out;
	}
	for (i = 0; i < n; i++) {
		qsort(ch[i], jobs[i].npaths, sizeof(**ch), cmp_change);
		rc = build(r, &mk, jobs[i].tree, ch[i], jobs[i].npaths, 0,
			   &oid);
		if (rc)
			goto out;
		jobs[i].out = xstrdup(oid.buf);
	}
	rc = 0;
out:
	if (mk.in >= 0)
		close(mk.in);
	if (mk.out >= 0)
		close(mk.out);
	if (mk.pid > 0)
		while (waitpid(mk.pid, NULL, 0) < 0 && errno == EINTR)
			;
	if (top)
		rm_tree(top);
	for (i = 0; i < n; i++) {
		if (ch[i])
			for (k = 0; k < jobs[i].npaths; k++)
				free(ch[i][k].oid);
		free(ch[i]);
		free(newmode[i]);
		if (rc) {
			free(jobs[i].out);
			jobs[i].out = NULL;
		}
	}
	free(ch);
	free(newmode);
	free(top);
	sb_release(&dir);
	sb_release(&f);
	sb_release(&blob);
	sb_release(&oid);
	sb_release(&patch[0]);
	sb_release(&patch[1]);
	return rc;
}
