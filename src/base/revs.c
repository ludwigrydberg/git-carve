// SPDX-License-Identifier: MIT
#include "base/revs.h"
#include "base/catfile.h"
#include "base/config.h"
#include "base/spawn.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EMPTY_TREE_SHA1 "4b825dc642cb6eb9a060e54bf8d69288fbee4904"

/* The questions repo_prefetch_startup asks ahead */
#define HEAD_INFO_ARGS                                     \
	"log", "-1", "--no-color", "--decorate-refs=HEAD", \
		"--decorate-refs=refs/heads/", "--format=%h %s%n%D"

#define UPSTREAM_ARGS \
	"rev-parse", "-q", "--verify", "--symbolic-full-name", "@{upstream}"

const char *repo_empty_tree(struct repo *r)
{
	struct strbuf out = STRBUF_INIT;
	char *head;

	if (r->empty_tree)
		return r->empty_tree;
	/*
	 * the object format from the length of an id, without git for
	 * SHA-1 or SHA-256
	 */
	head = repo_rev(r, "HEAD");
	if (head && (strlen(head) == 40 || strlen(head) == 64)) {
		r->empty_tree = xstrdup(
			strlen(head) == 40 ?
				EMPTY_TREE_SHA1 :
				"6ef19b41225c5369f1c104d45d8d85efa9b057b53b14b4b9"
				"b939dd74decc5321");
		free(head);
		return r->empty_tree;
	}
	free(head);
	if (git_in(r, "", 0, &out, "hash-object", "-t", "tree", "--stdin",
		   NULL) == 0) {
		sb_rtrim(&out);
		r->empty_tree = sb_detach(&out);
	} else {
		sb_release(&out);
		r->empty_tree = xstrdup(EMPTY_TREE_SHA1);
	}
	return r->empty_tree;
}

void repo_prefetch_startup(struct repo *r)
{
	struct argv a[] = { ARGV_INIT, ARGV_INIT, ARGV_INIT };
	size_t i;

	argv_pushl(&a[0], HEAD_INFO_ARGS, NULL);
	argv_pushl(&a[1], CONFIG_ARGS, NULL);
	argv_pushl(&a[2], UPSTREAM_ARGS, NULL);
	for (i = 0; i < ARRAY_SIZE(a); i++) {
		repo_prefetch(r, &a[i]);
		argv_clear(&a[i]);
	}
}

int repo_commit_message(struct repo *r, const char *rev, struct strbuf *out)
{
	struct strbuf obj = STRBUF_INIT;
	const char *body;
	char type[16];
	size_t len;

	if (repo_cat(r, rev, &obj, type) || strcmp(type, "commit")) {
		sb_release(&obj);
		return -1;
	}
	/* the headers end at the first empty line */
	body = strstr(sb_str(&obj), "\n\n");
	body = body ? body + 2 : obj.buf + obj.len;
	len = obj.len - (size_t)(body - obj.buf);
	sb_add(out, body, len);
	sb_release(&obj);
	return 0;
}

char *repo_commit_subject(struct repo *r, const char *rev)
{
	struct strbuf msg = STRBUF_INIT, sub = STRBUF_INIT;
	const char *p, *end;

	if (repo_commit_message(r, rev, &msg)) {
		sb_release(&msg);
		return NULL;
	}
	/* the first paragraph, its lines joined by spaces, as %s */
	p = sb_str(&msg);
	while (*p == '\n')
		p++;
	for (; *p; p = end + 1) {
		size_t n;

		end = strchr(p, '\n');
		n = end ? (size_t)(end - p) : strlen(p);
		while (n && (p[n - 1] == ' ' || p[n - 1] == '\t'))
			n--;
		if (!n)
			break;
		if (sub.len)
			sb_add(&sub, " ", 1);
		sb_add(&sub, p, n);
		if (!end)
			break;
	}
	sb_release(&msg);
	if (!sub.buf)
		sb_add(&sub, "", 0);
	return sb_detach(&sub);
}

void repo_index_is(struct repo *r, const char *treeish)
{
	struct strbuf spec = STRBUF_INIT;

	free(r->ix_tree);
	free(r->ix_tree_stamp);
	sb_addf(&spec, "%s^{tree}", treeish);
	r->ix_tree = repo_rev(r, spec.buf);
	r->ix_tree_stamp = r->ix_tree ? repo_index_stamp(r) : NULL;
	sb_release(&spec);
}

bool have_head(struct repo *r)
{
	return repo_rev_status(r, "HEAD^{commit}") == 0;
}

char *resolve_commit(struct repo *r, const char *rev)
{
	struct strbuf spec = STRBUF_INIT;
	char *id;

	sb_addf(&spec, "%s^{commit}", rev);
	id = repo_rev(r, spec.buf);
	sb_release(&spec);
	return id;
}

char *parent_of(struct repo *r, const char *commit)
{
	struct strbuf spec = STRBUF_INIT;
	char *id;

	sb_addf(&spec, "%s^", commit);
	id = repo_rev(r, spec.buf);
	sb_release(&spec);
	return id;
}

char *repo_upstream(struct repo *r)
{
	char *up = git_line(r, UPSTREAM_ARGS, NULL);

	sb_reset(&r->err);
	if (up && !*up) {
		free(up);
		return NULL;
	}
	return up;
}

/* What the symbolic ref name points at as a full ref name, or NULL. */
static char *symref_target(struct repo *r, const char *dir, const char *name)
{
	struct strbuf f = STRBUF_INIT, data = STRBUF_INIT;
	char *target = NULL;

	if (git_path_exists(r, "reftable")) {
		/* the reftable backend keeps no files, ask git */
		sb_addf(&f, "refs/remotes/%s", name);
		target = git_line(r, "symbolic-ref", "-q", f.buf, NULL);
		sb_reset(&r->err);
	} else {
		sb_addf(&f, "%s/%s", dir, name);
		if (!read_file(f.buf, &data) &&
		    starts_with(sb_str(&data), "ref: refs/remotes/")) {
			sb_rtrim(&data);
			target = xstrdup(data.buf + 5);
		}
	}
	if (target && !*target) {
		free(target);
		target = NULL;
	}
	sb_release(&f);
	sb_release(&data);
	return target;
}

char *repo_remote_head(struct repo *r)
{
	const char *dir = repo_git_path(r, "refs/remotes");
	struct strbuf name = STRBUF_INIT;
	char *target;
	DIR *d;

	if (!dir)
		return NULL;
	target = symref_target(r, dir, "origin/HEAD");
	if (target || git_path_exists(r, "reftable"))
		return target;
	/* no origin: the HEAD of the only remote that has one */
	d = opendir(dir);
	while (d) {
		struct dirent *e = readdir(d);
		char *t;

		if (!e)
			break;
		if (e->d_name[0] == '.')
			continue;
		sb_reset(&name);
		sb_addf(&name, "%s/HEAD", e->d_name);
		t = symref_target(r, dir, name.buf);
		if (t && target) {
			free(t);
			free(target);
			target = NULL;
			break;
		}
		if (t)
			target = t;
	}
	if (d)
		closedir(d);
	sb_release(&name);
	return target;
}

int repo_head_info(struct repo *r, char **branch, char **line)
{
	struct strbuf out = STRBUF_INIT;
	char *nl;

	*branch = *line = NULL;
	if (!git_out(r, &out, HEAD_INFO_ARGS, NULL) &&
	    (nl = strchr(sb_str(&out), '\n'))) {
		const char *arrow = strstr(nl + 1, "HEAD -> "), *end;

		*line = xstrndup(out.buf, (size_t)(nl - out.buf));
		/* the names are separated by ", " (a name has no space) */
		if (arrow) {
			arrow += 8;
			end = strstr(arrow, ", ");
			*branch = xstrndup(arrow, end ? (size_t)(end - arrow) :
							strcspn(arrow, "\n"));
		}
	} else {
		/* before the first commit, the branch it will be on */
		*branch = git_line(r, "symbolic-ref", "--short", "-q", "HEAD",
				   NULL);
		sb_reset(&r->err);
	}
	sb_release(&out);
	return 0;
}

char *repo_commit_oneline(struct repo *r, const char *rev, bool quote)
{
	return git_line(r, "log", "-1", "--no-color",
			quote ? "--format=%h \"%s\"" : "--format=%h %s", rev,
			"--", NULL);
}

int repo_log_commits(struct repo *r, const char *format, char *const *ids,
		     size_t n, struct strbuf *out)
{
	struct strbuf fmt = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	size_t i;
	int rc;

	if (!n)
		return 0;
	sb_addf(&fmt, "--format=%s", format);
	argv_pushl(&a, "log", "--no-walk=unsorted", "--no-color", fmt.buf,
		   NULL);
	for (i = 0; i < n; i++)
		argv_push(&a, ids[i]);
	rc = run_git(&a, NULL, out, NULL);
	argv_clear(&a);
	sb_release(&fmt);
	return rc;
}

int repo_recent_commits(struct repo *r, const char *rev, int n,
			struct strbuf *out)
{
	char num[32];

	snprintf(num, sizeof(num), "-n%d", n);
	return git_out(r, out, "log", "--no-color", "--no-merges", num,
		       "--format=%H %h %s", rev, "--", NULL);
}

int repo_first_parents(struct repo *r, const char *rev, size_t count,
		       const char *except, struct strbuf *out)
{
	struct strbuf excl = STRBUF_INIT;
	char num[32];
	int rc;

	snprintf(num, sizeof(num), "-n%zu", count);
	sb_addf(&excl, "--decorate-refs-exclude=refs/heads/%s",
		except ? except : "");
	/* the branches at each commit come with it (%D): no git more */
	rc = git_out(r, out, "log", "--first-parent", "--no-color",
		     "--decorate=full", "--decorate-refs=refs/heads/",
		     "--decorate-refs=refs/remotes/", excl.buf,
		     "--format=%H%x1f%P%x1f%D%x1f"
		     "%(trailers:unfold,separator=%x1e)%x1f%h %s",
		     num, rev, "--", NULL);
	sb_release(&excl);
	return rc;
}

void commit_parents(const char *obj, struct argv *out)
{
	const char *end = strstr(obj, "\n\n"), *p = obj;

	/* the headers only: a "parent" line of the message is no parent */
	if (!end)
		end = obj + strlen(obj);
	while (p < end) {
		const char *eol = memchr(p, '\n', (size_t)(end - p));
		size_t len = eol ? (size_t)(eol - p) : (size_t)(end - p);

		if (len > 7 && !strncmp(p, "parent ", 7)) {
			char *id = xstrndup(p + 7, len - 7);

			argv_push(out, id);
			free(id);
		}
		if (!eol)
			break;
		p = eol + 1;
	}
}
