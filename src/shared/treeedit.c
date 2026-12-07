// SPDX-License-Identifier: MIT
/* Patches applied to trees, without the index or the work tree (treeedit.h). */
#include "shared/treeedit.h"

#include <errno.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "base/catfile.h"
#include "base/spawn.h"
#include "change/treebuild.h"

#define NOT_SIMPLE_MSG TREE_NOT_SIMPLE_MSG

/*
 * The mode and blob of path in tree, or *found false when there is none.
 * Returns 1 for a link, a submodule or a folder there.
 */
static int tree_lookup(struct repo *r, const char *tree, const char *path,
		       char *mode, struct strbuf *oid, bool *found)
{
	int rc = tree_entry_of(r, tree, path, mode, oid, found);

	if (!rc && *found && strcmp(mode, "100644") && strcmp(mode, "100755"))
		rc = tree_not_simple(r, path);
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
		"rename ",	 "copy ",
		"old mode ",	 "new mode ",
		"similarity ",	 "dissimilarity ",
		"Binary files ", "GIT binary patch",
		"diff --git \"", "--- \"",
		"+++ \"",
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
				return tree_not_simple(r, refused[i]);
		if (mem_starts_with(l, len, "diff --git a/")) {
			size_t rest = len - 13, lp = (rest - 3) / 2;
			const char *p = l + 13;

			if (rest < 5 || (rest - 3) % 2 ||
			    memcmp(p + lp, " b/", 3) ||
			    memcmp(p, p + lp + 3, lp))
				return tree_not_simple(r, "its paths differ");
			for (cur = 0; cur < j->npaths; cur++)
				if (strlen(j->paths[cur]) == lp &&
				    !memcmp(j->paths[cur], p, lp))
					break;
			if (cur == j->npaths)
				return tree_not_simple(r,
						       "a path not asked for");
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
			m = (const char *)memchr(m + 1, ' ',
						 len - (size_t)(m + 1 - l)) +
			    1;
			if (len - (size_t)(m - l) != 6 ||
			    (memcmp(m, "100644", 6) && memcmp(m, "100755", 6)))
				return tree_not_simple(r,
						       "a link or a submodule");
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

	sb_addf(&env0, "GIT_CEILING_DIRECTORIES=%.*s", (int)(slash - top), top);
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
		       struct tree_change **ch, char (**newmode)[8])
{
	struct strbuf f = STRBUF_INIT, paths = STRBUF_INIT, oids = STRBUF_INIT;
	const char *pos, *line;
	int rc = -1, pass;
	size_t i, k, len;

	/* first the paths, then the ids git gave them in that order */
	for (pass = 0; pass < 2; pass++) {
		for (i = 0; i < n; i++)
			for (k = 0; k < jobs[i].npaths; k++) {
				struct tree_change *c = &ch[i][k];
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
					snprintf(c->mode, sizeof(c->mode), "%s",
						 *newmode[i][k] ?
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
	sb_release(&oids);
	return rc;
}

int trees_apply(struct repo *r, struct tree_job *jobs, size_t n)
{
	struct strbuf dir = STRBUF_INIT, f = STRBUF_INIT, blob = STRBUF_INIT,
		      oid = STRBUF_INIT,
		      patch[2] = { STRBUF_INIT, STRBUF_INIT };
	char (**newmode)[8] = xcalloc(n ? n : 1, sizeof(*newmode));
	struct tree_change **ch = xcalloc(n ? n : 1, sizeof(*ch));
	const char *tmp = getenv("TMPDIR");
	struct tree_builder mk = TREE_BUILDER_INIT;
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
				rc = tree_not_simple(r, "a newline in a path");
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
	if (tree_builder_start(r, &mk))
		goto out;
	for (i = 0; i < n; i++) {
		rc = tree_build(r, &mk, jobs[i].tree, ch[i], jobs[i].npaths,
				&oid);
		if (rc)
			goto out;
		jobs[i].out = xstrdup(oid.buf);
	}
	rc = 0;
out:
	tree_builder_end(&mk);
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
