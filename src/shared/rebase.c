// SPDX-License-Identifier: MIT
/*
 * The rebase plumbing the operations share. It starts one that stops at a
 * commit, tells where it is, continues and aborts it, and checks what it
 * replayed. Rebases are "git rebase -i" with a scripted sequence editor,
 * and user configuration and hooks apply as usual.
 */
#include "shared/rebase.h"
#include "shared/opstate.h"
#include "base/spawn.h"
#include "base/catfile.h"
#include "base/revs.h"
#include "base/config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/*
 * The commits above id up to head that check_series_commit listed (git
 * rev-list --parents --boundary), for list_commits.
 */
struct series_list {
	char *id, *head;
	struct strbuf list;
};

static void sl_cache_release(struct repo *r)
{
	struct series_list *c = r->series;

	if (!c)
		return;
	free(c->id);
	free(c->head);
	sb_release(&c->list);
	free(c);
	r->series = NULL;
}

static struct series_list *sl_cache(struct repo *r)
{
	if (!r->series) {
		r->series = xcalloc(1, sizeof(*r->series));
		repo_on_release(r, sl_cache_release);
	}
	return r->series;
}

#define AUTOSTASH_CONFLICT "Applying autostash resulted in conflicts"

bool rebase_in_progress(struct repo *r)
{
	return git_path_exists(r, "rebase-merge") ||
	       git_path_exists(r, "rebase-apply");
}

/*
 * $GIT_DIR/name into out, found from the carve dir, which is
 * $GIT_DIR/carve, without running git.
 */
static void git_dir_path(struct repo *r, const char *name, struct strbuf *out)
{
	sb_addf(out, "%.*s%s",
		(int)(strrchr(r->carve_dir, '/') + 1 - r->carve_dir),
		r->carve_dir, name);
}

int rebase_amend_follow(struct repo *r, const char *was, const char *now)
{
	struct strbuf path = STRBUF_INIT, cur = STRBUF_INIT;
	int rc = 0;

	git_dir_path(r, "rebase-merge/amend", &path);
	if (read_file(path.buf, &cur))
		goto out; /* nothing to follow without an edit stop */
	sb_rtrim(&cur);
	if (!strcmp(sb_str(&cur), was)) {
		sb_reset(&cur);
		sb_addf(&cur, "%s\n", now);
		if (write_file(path.buf, cur.buf, cur.len))
			rc = repo_err(r, "cannot write %s", path.buf);
	}
out:
	sb_release(&path);
	sb_release(&cur);
	return rc;
}

char *rebase_onto(struct repo *r)
{
	static const char *const files[] = { "rebase-merge/onto",
					     "rebase-apply/onto" };
	struct strbuf path = STRBUF_INIT, sb = STRBUF_INIT;
	char *res = NULL;
	size_t i;

	for (i = 0; i < ARRAY_SIZE(files) && !res; i++) {
		sb_reset(&path);
		sb_reset(&sb);
		git_dir_path(r, files[i], &path);
		if (!read_file(path.buf, &sb)) {
			sb_rtrim(&sb);
			if (sb.len)
				res = sb_detach(&sb);
		}
	}
	sb_release(&path);
	sb_release(&sb);
	return res;
}

/* The number in file name of $GIT_DIR, or 0. */
static int git_path_num(struct repo *r, const char *name)
{
	struct strbuf p = STRBUF_INIT, sb = STRBUF_INIT;
	int n = 0;

	git_dir_path(r, name, &p);
	if (!read_file(p.buf, &sb))
		n = (int)number_or(sb_str(&sb), 0);
	sb_release(&p);
	sb_release(&sb);
	return n;
}

bool rebase_step(struct repo *r, int *step, int *total)
{
	*step = git_path_num(r, "rebase-merge/msgnum");
	*total = git_path_num(r, "rebase-merge/end");
	if (!*step) {
		*step = git_path_num(r, "rebase-apply/next");
		*total = git_path_num(r, "rebase-apply/last");
	}
	return *step > 0;
}

bool foreign_rebase(struct repo *r)
{
	struct strbuf mode = STRBUF_INIT;
	bool res;

	if (!rebase_in_progress(r) || git_path_exists(r, "carve/op"))
		return false;
	state_read(r, "mode", &mode);
	res = !starts_with(sb_str(&mode), "older");
	sb_release(&mode);
	return res;
}

int count_conflicts(struct repo *r)
{
	const char *pos, *end, *l, *prev = NULL;
	struct strbuf out = STRBUF_INIT;
	size_t len, plen = 0;
	int n = 0;

	if (git_out(r, &out, "ls-files", "--unmerged", NULL)) {
		sb_release(&out);
		return 0;
	}
	pos = sb_str(&out);
	end = sb_str(&out) + out.len;
	while ((l = next_line(&pos, end, &len))) {
		const char *tab = memchr(l, '\t', len);
		size_t pl;

		if (!tab)
			continue;
		pl = len - (size_t)(tab + 1 - l);
		if (!prev || pl != plen || memcmp(prev, tab + 1, pl))
			n++;
		prev = tab + 1;
		plen = pl;
	}
	sb_release(&out);
	return n;
}

/*
 * In the output of rev-list --parents --boundary <id>..HEAD, whether id is
 * a boundary commit, or HEAD itself when nothing is listed, and whether a
 * listed commit has more than one parent. Returns true.
 */
static bool series_check(const char *list, const char *id, bool *ancestor,
			 bool *merges)
{
	const char *pos = list, *end = list + strlen(list), *l;
	size_t len, idl = strlen(id);

	*ancestor = !*list;
	*merges = false;
	while ((l = next_line(&pos, end, &len))) {
		const char *sp = memchr(l, ' ', len);

		if (*l == '-') {
			*ancestor |= len - 1 >= idl &&
				     !strncmp(l + 1, id, idl) &&
				     (len - 1 == idl || l[1 + idl] == ' ');
			continue;
		}
		/* "<commit> <parent> <parent>": a merge */
		if (sp && memchr(sp + 1, ' ', len - (size_t)(sp + 1 - l)))
			*merges = true;
	}
	return true;
}

int check_series_commit(struct repo *r, const char *commit, char **full)
{
	struct strbuf range = STRBUF_INIT, out = STRBUF_INIT;
	struct strbuf obj = STRBUF_INIT;
	char *id, *head = NULL;
	bool ancestor, merges;
	int np = 0, rc = -1;

	*full = NULL;
	if (foreign_rebase(r))
		return repo_err(r, YOUR_REBASE_MSG);
	if (rebase_in_progress(r))
		return repo_err(r, REBASE_BUSY_MSG);
	if (op_in_progress(r))
		return repo_err(r, OP_BUSY_MSG);
	id = resolve_commit(r, commit);
	if (!id)
		return repo_err(r, "unknown commit '%s'", commit);
	/* its own parents from the commit object, through cat-file */
	if (repo_cat(r, id, &obj, NULL))
		goto out;
	{
		struct argv parents = ARGV_INIT;

		commit_parents(sb_str(&obj), &parents);
		np = (int)parents.n;
		argv_clear(&parents);
	}
	if (np > 1) {
		repo_err(r, "%.7s is a merge commit", id);
		goto out;
	}
	/*
	 * One git for the rest, the commits above it with their parents
	 * and the boundary, which shows up when it is an ancestor.
	 */
	sb_addf(&range, "%s..HEAD", id);
	head = repo_rev(r, "HEAD");
	/* the same commit asked for again, with HEAD where it was */
	if (head && sl_cache(r)->id && sl_cache(r)->head &&
	    !strcmp(sl_cache(r)->id, id) && !strcmp(sl_cache(r)->head, head))
		sb_add(&out, sb_str(&sl_cache(r)->list), sl_cache(r)->list.len);
	else if (git_out(r, &out, "rev-list", "--parents", "--boundary",
			 range.buf, NULL))
		goto out;
	if (!series_check(sb_str(&out), id, &ancestor, &merges))
		goto out;
	if (!ancestor) {
		repo_err(r, "%.7s is not an ancestor of HEAD", id);
		goto out;
	}
	if (merges) {
		repo_err(r,
			 "there are merges between %.7s and HEAD; "
			 "linearize the series first",
			 id);
		goto out;
	}
	/* the commits above it are kept for list_commits while HEAD stays */
	free(sl_cache(r)->id);
	free(sl_cache(r)->head);
	sl_cache(r)->id = xstrdup(id);
	sl_cache(r)->head = head;
	head = NULL;
	sb_release(&sl_cache(r)->list);
	sb_add(&sl_cache(r)->list, sb_str(&out), out.len);
	*full = id;
	id = NULL;
	rc = 0;
out:
	free(id);
	free(head);
	sb_release(&range);
	sb_release(&out);
	sb_release(&obj);
	return rc;
}

/*
 * lo..tip, oldest first and lo itself first if incl, from what
 * check_series_commit listed. lo is its commit, and tip and HEAD are still
 * the HEAD it listed from. The series is linear, and that listing has
 * every commit after its child.
 */
static bool listed(struct repo *r, const char *lo, const char *tip, bool incl,
		   struct strbuf *out)
{
	char **ids = NULL, *head, *t;
	const char *pos, *end, *l;
	size_t len, n = 0, i;
	bool ok;

	if (!sl_cache(r)->id || !sl_cache(r)->head ||
	    strcmp(lo, sl_cache(r)->id))
		return false;
	head = repo_rev(r, "HEAD");
	t = !strcmp(tip, "HEAD") ? NULL : repo_rev(r, tip);
	ok = head && !strcmp(head, sl_cache(r)->head) &&
	     (!t || !strcmp(t, sl_cache(r)->head));
	free(head);
	free(t);
	if (!ok)
		return false;
	pos = sb_str(&sl_cache(r)->list);
	end = pos + sl_cache(r)->list.len;
	while ((l = next_line(&pos, end, &len))) {
		if (*l == '-')
			continue; /* the boundary is lo */
		ids = xrealloc(ids, (n + 1) * sizeof(*ids));
		ids[n++] = xstrndup(l, strcspn(l, " \n"));
	}
	if (incl)
		sb_addf(out, "%s\n", lo);
	for (i = n; i-- > 0;) {
		sb_addf(out, "%s\n", ids[i]);
		free(ids[i]);
	}
	free(ids);
	return true;
}

int list_commits(struct repo *r, const char *range, struct strbuf *out)
{
	const char *dots = strstr(range, "..");

	if (dots && dots[2] != '.' && sl_cache(r)->id) {
		char *lo = xstrndup(range, (size_t)(dots - range));
		const char *tip = dots[2] ? dots + 2 : "HEAD";
		bool done = listed(r, lo, tip, false, out);

		if (!done) {
			/* from its parent, the commit itself first */
			char *p = parent_of(r, sl_cache(r)->id);

			done = p && !strcmp(p, lo) &&
			       listed(r, sl_cache(r)->id, tip, true, out);
			free(p);
		}
		free(lo);
		if (done)
			return 0;
	}
	return git_out(r, out, "rev-list", "--reverse", range, NULL) ? -1 : 0;
}

/* Trees of the given commits (one id per line), one per line. */
static int trees_of(struct repo *r, const char *ids, struct strbuf *out)
{
	const char *end = ids + strlen(ids);
	struct strbuf e = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	const char *pos = ids;
	const char *l;
	size_t len;
	int rc;

	argv_pushl(&a, "log", "--no-walk=unsorted", "--format=%T", NULL);
	while ((l = next_line(&pos, end, &len))) {
		char *id = xstrndup(l, len);

		argv_push(&a, id);
		free(id);
	}
	if (a.n == 3) {
		argv_clear(&a);
		return 0;
	}
	rc = run_git(&a, NULL, out, &e);
	if (rc)
		git_fail(r, "git log", &e);
	argv_clear(&a);
	sb_release(&e);
	return rc ? -1 : 0;
}

static const char *nth_line(const char *s, size_t n)
{
	while (n-- && s) {
		s = strchr(s, '\n');
		if (s)
			s++;
	}
	return s;
}

int check_replayed(struct repo *r, const char *old_ids, const char *range)
{
	struct strbuf ids = STRBUF_INIT, ot = STRBUF_INIT, nt = STRBUF_INIT;
	size_t no, nn, i;
	int rc = 1;

	if (!old_ids || list_commits(r, range, &ids))
		goto unknown;
	no = count_lines(old_ids, strlen(old_ids));
	nn = count_lines(ids.buf, ids.len);
	if (no != nn) {
		rc = repo_err(r,
			      "the replayed series differs: %zu commits "
			      "became %zu",
			      no, nn);
		goto out;
	}
	if (trees_of(r, old_ids, &ot) || trees_of(r, sb_str(&ids), &nt))
		goto unknown;
	for (i = 0; i < no; i++) {
		const char *a = nth_line(sb_str(&ot), i);
		const char *b = nth_line(sb_str(&nt), i);

		if (!a || !b || strncmp(a, b, strcspn(a, "\n"))) {
			rc = repo_err(
				r,
				"the replayed series differs: %.7s became %.7s "
				"with a different tree",
				nth_line(old_ids, i),
				nth_line(sb_str(&ids), i));
			goto out;
		}
	}
	rc = 0;
	goto out;
unknown:
	repo_err(r, "the series is replayed, but git could not list it to "
		    "check its trees");
out:
	sb_release(&ids);
	sb_release(&ot);
	sb_release(&nt);
	return rc;
}

/*
 * The name of a remote-tracking branch in decorations d ("nn/main,
 * nn/HEAD"), one that is not a HEAD if there is one, into out.
 */
static void deco_name(const char *d, size_t len, struct strbuf *out)
{
	const char *end = d + len, *p = d;

	sb_reset(out);
	while (p < end) {
		const char *comma = memchr(p, ',', (size_t)(end - p));
		size_t n = (size_t)((comma ? comma : end) - p);
		bool head = n >= 5 && !memcmp(p + n - 5, "/HEAD", 5);

		if (!out->len || !head) {
			sb_reset(out);
			sb_add(out, p, n);
			if (!head)
				return;
		}
		p = comma ? comma + 2 : end;
	}
}

char *series_end(struct repo *r, const char *tip, char **name, long *count)
{
	struct strbuf out = STRBUF_INIT, spec = STRBUF_INIT, nm = STRBUF_INIT;
	const char *me = getenv("GIT_COMMITTER_EMAIL"), *p, *l, *stop;
	char *def = repo_remote_head(r), *end = NULL;
	size_t n = 0, cap = 0, len, k;
	const char **lines = NULL;
	bool foreign = false;
	size_t *lens = NULL;
	long cut = -1;

	*name = NULL;
	if (!def)
		return NULL;
	if (!me || !*me)
		me = repo_config(r, "user.email");
	sb_addf(&spec, "%s..%s", def, tip);
	if (git_out(r, &out, "log", "--first-parent", "--no-show-signature",
		    "--format=%H%x00%ce%x00%D", "--decorate-refs=refs/remotes/",
		    spec.buf, "--", NULL)) {
		/* a default branch that is gone: every remote, as before */
		sb_reset(&r->err);
		goto out;
	}
	/* newest first, walked from the oldest up */
	p = out.buf;
	while ((l = next_line(&p, out.buf + out.len, &len))) {
		if (n == cap) {
			cap = cap ? 2 * cap : 64;
			lines = xrealloc(lines, cap * sizeof(*lines));
			lens = xrealloc(lens, cap * sizeof(*lens));
		}
		lens[n] = len;
		lines[n++] = l;
	}
	for (k = n; k-- > 0;) {
		const char *ce, *deco;

		l = lines[k];
		stop = l + lens[k];
		ce = memchr(l, '\0', (size_t)(stop - l));
		deco = ce ? memchr(ce + 1, '\0', (size_t)(stop - ce - 1)) :
			    NULL;
		if (!deco)
			continue;
		ce++;
		deco++;
		if (!me || (size_t)(deco - 1 - ce) != strlen(me) ||
		    strncasecmp(ce, me, strlen(me)))
			foreign = true;
		if (deco < stop && foreign) {
			/* a branch of someone else's: the series is above */
			cut = (long)k;
			deco_name(deco, (size_t)(stop - deco), &nm);
			foreign = false;
		}
	}
	if (cut >= 0) {
		end = xstrndup(lines[cut], 40);
		end[strcspn(end, "\0")] = '\0';
		*name = sb_detach(&nm);
		*count = cut;
	} else {
		end = xstrdup(def);
		*name = xstrdup(def + strlen("refs/remotes/"));
		*count = (long)n;
	}
out:
	free(def);
	free(lines);
	free(lens);
	sb_release(&out);
	sb_release(&spec);
	sb_release(&nm);
	return end;
}

int series_revs(struct repo *r, struct argv *a, char **name)
{
	char *up = repo_upstream(r);
	char num[32];

	if (name)
		*name = NULL;
	if (up) {
		argv_push(a, "HEAD");
		argv_push(a, "--not");
		argv_push(a, up);
		if (name)
			*name = xstrdup(up +
					(starts_with(up, "refs/remotes/") ? 13 :
					 starts_with(up, "refs/heads/")	  ? 11 :
									    0));
		free(up);
		return 0;
	}
	if (repo_has_remotes(r)) {
		char *nm, *end;
		long cnt;

		end = series_end(r, "HEAD", &nm, &cnt);
		if (end) {
			argv_pushl(a, "HEAD", "--not", end, NULL);
			free(end);
			if (name)
				*name = nm;
			else
				free(nm);
			return 0;
		}
		argv_pushl(a, "HEAD", "--not", "--remotes", NULL);
		if (name)
			*name = xstrdup("pushed");
		return 0;
	}
	snprintf(num, sizeof(num), "-n%d", SERIES_MAX);
	argv_pushl(a, num, "HEAD", NULL);
	return 1;
}

int series_list(struct repo *r, struct strbuf *out, char **base)
{
	struct argv a = ARGV_INIT;
	int rc;

	argv_pushl(&a, "log", "--first-parent",
		   "--format=%H %h %s%x1f%P%x1f"
		   "%(trailers:unfold,separator=%x1e)",
		   NULL);
	series_revs(r, &a, base);
	argv_push(&a, "--");
	rc = git_argv(r, &a, out, NULL);
	argv_clear(&a);
	return rc ? repo_err(r, "cannot list the series") : 0;
}

int series_older(struct repo *r, const struct strbuf *log, int n,
		 struct strbuf *out)
{
	const char *last = NULL, *p = sb_str(log), *end = p + log->len, *l;
	struct strbuf from = STRBUF_INIT;
	char num[32];
	size_t len;

	/* under the last commit of the series, or HEAD for none */
	while ((l = next_line(&p, end, &len)))
		last = l;
	if (last)
		sb_addf(&from, "%.*s^", (int)strcspn(last, " "), last);
	else
		sb_adds(&from, "HEAD");
	snprintf(num, sizeof(num), "-n%d", n);
	if (git_out(r, out, "log", "--first-parent", "--format=%H %h %s", num,
		    from.buf, "--", NULL)) {
		/* a root commit has nothing under it */
		sb_reset(out);
		sb_reset(&r->err);
	}
	sb_release(&from);
	return 0;
}

long series_count(struct repo *r, const char *tip, const char *base)
{
	struct strbuf spec = STRBUF_INIT;
	char *cnt;
	long n;

	if (base) {
		sb_addf(&spec, "^%s", base);
		cnt = git_line(r, "rev-list", "--count", "--first-parent", tip,
			       spec.buf, NULL);
	} else {
		cnt = git_line(r, "rev-list", "--count", "--first-parent", tip,
			       "--not", "--remotes", NULL);
	}
	n = number_or(cnt, -1);
	free(cnt);
	sb_release(&spec);
	return n;
}

int rebase_start(struct repo *r, const char *base, const char *seq,
		 unsigned int flags, struct strbuf *err)
{
	const char *env[] = { NULL, GIT_EDITOR_QUIET, NULL };
	struct run_opts o = { .env = env };
	struct strbuf envs = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	int rc;

	sb_addf(&envs, "GIT_SEQUENCE_EDITOR=%s", seq ? seq : "true");
	env[0] = envs.buf;
	argv_pushl(&a, "rebase", "-i", "--no-autostash",
		   flags & REBASE_AUTOSQUASH ? "--autosquash" :
					       "--no-autosquash",
		   NULL);
	if (flags & REBASE_DROP_EMPTY)
		argv_push(&a, "--empty=drop");
	argv_push(&a, base ? base : "--root");
	rc = run_git(&a, &o, NULL, err);
	argv_clear(&a);
	sb_release(&envs);
	return rc;
}

int rebase_edit_at(struct repo *r, const char *commit, const char *break_after)
{
	struct strbuf ed = STRBUF_INIT, e = STRBUF_INIT;
	char *parent = parent_of(r, commit);
	char *head = NULL;
	int rc = -1;

	/*
	 * The sequence editor marks commit "edit" and adds "break" after
	 * break_after. Git runs it as sh -c '<editor> "$@"', and the
	 * trailing '#' swallows the "$@" it appends.
	 */
	sb_addf(&ed,
		"awk -v c=%s -v b=%s '"
		"($1 == \"pick\" || $1 == \"p\") && index(c, $2) == 1 && !e "
		"{ $1 = \"edit\"; e = 1 } "
		"{ print } "
		"b != \"\" && ($1 == \"pick\" || $1 == \"p\" || $1 == \"edit\") "
		"&& index(b, $2) == 1 { print \"break\" }"
		"' \"$1\" >\"$1.carve\" && mv \"$1.carve\" \"$1\" #",
		commit, break_after ? break_after : "\"\"");
	rebase_start(r, parent, ed.buf, 0, &e);
	head = repo_rev(r, "HEAD");
	if (!rebase_in_progress(r) || !head || strcmp(head, commit)) {
		git_fail(r, "git rebase", &e);
		if (rebase_in_progress(r))
			rebase_abort(r);
		if (!r->err.len)
			repo_err(r, "rebase did not stop at %.7s", commit);
		rc = -1;
	} else {
		rc = 0;
	}
	free(parent);
	free(head);
	sb_release(&ed);
	sb_release(&e);
	return rc;
}

int rebase_continue(struct repo *r)
{
	struct strbuf e = STRBUF_INIT, out = STRBUF_INIT;
	struct run_opts o = { .env = git_quiet_editor };
	struct argv a = ARGV_INIT;
	int rc;

	argv_pushl(&a, "rebase", "--continue", NULL);
	rc = run_git(&a, &o, &out, &e);
	argv_clear(&a);
	if (strstr(sb_str(&e), AUTOSTASH_CONFLICT) ||
	    strstr(sb_str(&out), AUTOSTASH_CONFLICT))
		repo_warn(r, "warning: re-applying your uncommitted changes "
			     "conflicted; they are kept in the stash list");
	/* a git that did not run or was killed has done nothing */
	if (rc >= 0 && rc < 128 && rebase_in_progress(r)) {
		if (rc)
			git_fail(r, "git rebase --continue", &e);
		rc = 1;
	} else if (rc) {
		git_fail(r, "git rebase --continue", &e);
		rc = -1;
	}
	sb_release(&e);
	sb_release(&out);
	return rc;
}

int rebase_abort(struct repo *r)
{
	return git_quiet(r, "rebase", "--abort", NULL) ? -1 : 0;
}

int rebase_stopped(struct repo *r, const char *what)
{
	int n = count_conflicts(r);

	state_str_set(r, "conflicted", "1");
	repo_err(r,
		 "%s stopped with %d conflicted file%s: resolve, stage "
		 "them, then {finish} to continue or {abort} to "
		 "give up",
		 what, n, n == 1 ? "" : "s");
	return 1;
}

int rebase_from(struct repo *r, const char *target, const char *seq,
		bool autosquash)
{
	char *parent = parent_of(r, target);
	struct strbuf e = STRBUF_INIT;
	int rc;

	rc = rebase_start(r, parent, seq, autosquash ? REBASE_AUTOSQUASH : 0,
			  &e);
	if (rebase_in_progress(r))
		rc = 1;
	else if (rc)
		rc = git_fail(r, "git rebase", &e);
	free(parent);
	sb_release(&e);
	return rc;
}
