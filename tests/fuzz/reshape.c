// SPDX-License-Identifier: MIT
/*
 * Randomized tests of the operations that reshape the series: drop, a move
 * into another commit or a new one, squash, squash into and absorb. Each
 * runs twice from the same start, as git carve does it (without a rebase
 * where git has git replay, 2.44 and newer) and through the rebase. The
 * dates are fixed, so the same commits have the same ids.
 *
 *   I10 the operation ends as the rebase ends it: the same commits, index
 *       and files, or the same refusal (but see twice)
 *   I11 drop takes the selected lines out of the commit, as the reference
 *       model takes them out of its file
 *   I12 move, squash and squash into keep the tip's tree and the commits
 *       below the oldest one changed, and a new commit after a newer one
 *       has its tree. A move that takes all the commit has leaves it out.
 *   I13 absorb leaves the work tree as it was with nothing staged and the
 *       series as long, and moves the tip only when it moved a block
 *   I14 a conflict aborted leaves HEAD, the index and the files as before
 *
 * FUZZ_VERBOSE=1 prints what each run without a rebase said and ran.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "base/git.h"
#include "ops/absorb.h"
#include "ops/move.h"
#include "ops/ops.h"
#include "ops/squash.h"
#include "read/status.h"
#include "shared/cdiff.h"
#include "shared/commit.h"
#include "fuzz.h"

static const char *const qfiles[] = { "r0.txt", "r1.txt" };

enum shape { DROP, INTO, NEW, SQUASH, INTO_OLDER, ABSORB, NSHAPES };
static const char *const shape_names[] = {
	"drop", "move", "new commit", "squash", "squash into", "absorb",
};
/* per shape: done, done without a rebase, refused, stopped on a conflict */
static unsigned long done_n[NSHAPES], fast_n[NSHAPES], refused_n[NSHAPES],
	stopped_n[NSHAPES];
/* done without a rebase where the rebase refuses */
static unsigned long only_n[NSHAPES];
/* the processes of the run as git carve does it, to tell a rebase */
#define TRACE ".git/reshape-trace"

/* Where an operation starts and ends. */
struct snap {
	char *head;
	char *index;
	struct strbuf status;
	struct strbuf q[2];
};

static void snap_take(struct snap *s)
{
	int i;

	memset(s, 0, sizeof(*s));
	s->head = rev("HEAD");
	s->index = git_line(&repo, "write-tree", NULL);
	if (!s->index)
		fatal("write-tree");
	if (git_out(&repo, &s->status, "status", "--porcelain", NULL))
		fatal("status");
	for (i = 0; i < 2; i++)
		read_file(qfiles[i], &s->q[i]);
}

static void snap_release(struct snap *s)
{
	free(s->head);
	free(s->index);
	sb_release(&s->status);
	sb_release(&s->q[0]);
	sb_release(&s->q[1]);
}

static bool sb_same(const struct strbuf *a, const struct strbuf *b)
{
	return a->len == b->len && !memcmp(sb_str(a), sb_str(b), a->len);
}

/* What of a and b differs, or NULL. */
static const char *snap_diff(const struct snap *a, const struct snap *b)
{
	if (strcmp(a->head, b->head))
		return "HEAD";
	if (strcmp(a->index, b->index))
		return "the index";
	if (!sb_same(&a->status, &b->status))
		return "the status";
	if (!sb_same(&a->q[0], &b->q[0]) || !sb_same(&a->q[1], &b->q[1]))
		return "the files";
	return NULL;
}

/* Back to s, which has nothing staged. */
static void snap_restore(const struct snap *s)
{
	int i;

	if (git_quiet(&repo, "reset", "-q", "--hard", s->head, NULL))
		fatal("reset");
	for (i = 0; i < 2; i++)
		if (write_file(qfiles[i], sb_str(&s->q[i]), s->q[i].len))
			fatal("write back");
}

struct op {
	enum shape shape;
	struct move_req m;
	const char *base; /* the series is base..HEAD */
	const char *into; /* squash into */
	const char *ids[2];
	size_t nids;
	int moved; /* absorb */
};

static int run_squash(struct op *o)
{
	struct squash_plan p;
	int rc;

	memset(&p, 0, sizeof(p));
	if (o->shape == SQUASH)
		rc = squash_plan(&repo, o->base, &p);
	else
		rc = squash_into_plan(&repo, o->into, o->ids, o->nids, NULL,
				      &p);
	if (!rc)
		rc = p.nfix ? squash_run(&repo, &p) : -1;
	squash_plan_release(&p);
	return rc;
}

static int run_absorb(struct op *o)
{
	struct strbuf range = STRBUF_INIT;
	struct absorb_hunk *plan = NULL;
	size_t n = 0;
	int rc;

	sb_addf(&range, "%s..HEAD", o->base);
	o->moved = 0;
	rc = absorb_plan(&repo, range.buf, &plan, &n);
	if (!rc)
		rc = absorb_apply_plan(&repo, range.buf, plan, n, &o->moved);
	absorb_plan_free(plan, n);
	sb_release(&range);
	return rc;
}

static int run_op(struct op *o)
{
	struct strbuf msg = STRBUF_INIT;
	int rc;

	if (o->shape == SQUASH || o->shape == INTO_OLDER)
		return run_squash(o);
	if (o->shape == ABSORB)
		return run_absorb(o);
	rc = move_lines(&repo, &o->m, &msg);
	sb_release(&msg);
	return rc;
}

/*
 * Run o once, through the rebase with rebase, to its end in *end. A
 * conflict is aborted. Returns as the operation, and its refusal in why.
 */
static int run_once(struct op *o, bool rebase, struct snap *end,
		    struct strbuf *why)
{
	const char *flags = getenv("GIT_CARVE_TEST_FLAGS");
	char *was = flags ? xstrdup(flags) : NULL;
	int rc;

	if (rebase)
		setenv("GIT_CARVE_TEST_FLAGS", "no-fast-move", 1);
	else
		setenv("GIT_CARVE_TRACE", TRACE, 1);
	sb_reset(&repo.err);
	rc = run_op(o);
	unsetenv("GIT_CARVE_TRACE");
	sb_reset(why);
	if (rc)
		sb_adds(why, sb_str(&repo.err));
	if (rc == 1 && op_abort(&repo))
		fatal("I14: abort");
	sb_reset(&repo.err);
	if (was)
		setenv("GIT_CARVE_TEST_FLAGS", was, 1);
	else
		unsetenv("GIT_CARVE_TEST_FLAGS");
	free(was);
	snap_take(end);
	return rc;
}

/* The last commits of both ends in full, for a failure. */
static void show_heads(const struct snap *a, const struct snap *b)
{
	struct strbuf la = STRBUF_INIT, lb = STRBUF_INIT;

	git_out(&repo, &la, "log", "--format=raw", "-6", a->head, NULL);
	git_out(&repo, &lb, "log", "--format=raw", "-6", b->head, NULL);
	fprintf(stderr, "--- without a rebase\n%s--- the rebase\n%s",
		sb_str(&la), sb_str(&lb));
	sb_release(&la);
	sb_release(&lb);
}

/*
 * I10 and I14: through the rebase and then as git carve does it, from
 * start, alike, except where the rebase refuses what git carve can do
 * without it. A move into a newer commit gives that commit its own tree
 * again, where the rebase applies the lines there and gives up when the
 * commits between changed the lines around them. The repository ends as
 * git carve leaves it.
 */
static int twice(struct op *o, const struct snap *start)
{
	struct strbuf why_a = STRBUF_INIT, why_b = STRBUF_INIT;
	int moved, rc, rc_b;
	struct snap a, b;
	const char *d;

	rc_b = run_once(o, true, &b, &why_b);
	moved = o->moved;
	snap_restore(start);
	unlink(TRACE);
	rc = run_once(o, false, &a, &why_a);
	if (getenv("FUZZ_VERBOSE")) {
		struct strbuf t = STRBUF_INIT;

		read_file(TRACE, &t);
		fprintf(stderr, "%s: %d %s\n%s\n", shape_names[o->shape], rc,
			sb_str(&why_a), sb_str(&t));
		sb_release(&t);
	}
	if (!rc && rc_b < 0 && strstr(sb_str(&why_b), "nothing changed")) {
		only_n[o->shape]++;
	} else if (rc != rc_b || (rc && !sb_same(&why_a, &why_b))) {
		fprintf(stderr, "  carve: %d %s\n  rebase: %d %s\n", rc,
			sb_str(&why_a), rc_b, sb_str(&why_b));
		fatal("I10: not as the rebase ends");
	} else if ((d = snap_diff(&a, &b))) {
		fprintf(stderr, "  %s differs\n", d);
		show_heads(&a, &b);
		fatal("I10: not as the rebase ends");
	} else if (o->moved != moved) {
		fatal("I10: absorb moved another number of blocks");
	}
	if (rc && (d = snap_diff(&a, start))) {
		fprintf(stderr, "  %s differs, %s\n", d, sb_str(&why_a));
		fatal("I14: not as before");
	}
	snap_release(&a);
	snap_release(&b);
	sb_release(&why_a);
	sb_release(&why_b);
	return rc;
}

/* Whether the run as git carve does it ran git rebase. */
static bool rebased(void)
{
	struct strbuf t = STRBUF_INIT;
	bool yes;

	read_file(TRACE, &t);
	yes = strstr(sb_str(&t), " rebase -i ") ||
	      strstr(sb_str(&t), " rebase --continue");
	sb_release(&t);
	return yes;
}

static char *at(int k)
{
	char spec[32];

	snprintf(spec, sizeof(spec), "HEAD~%d", k);
	return rev(spec);
}

static int count_since(const char *base)
{
	struct strbuf range = STRBUF_INIT;
	char *n;
	int c;

	sb_addf(&range, "%s..HEAD", base);
	n = git_line(&repo, "rev-list", "--count", range.buf, NULL);
	if (!n)
		fatal("rev-list");
	c = atoi(n);
	free(n);
	sb_release(&range);
	return c;
}

/* The blob of path in commit, into out (nothing when it has none). */
static void blob_at(const char *commit, const char *path, struct strbuf *out)
{
	struct strbuf spec = STRBUF_INIT;

	sb_addf(&spec, "%s:%s", commit, path);
	if (git_out(&repo, out, "cat-file", "-p", spec.buf, NULL))
		sb_reset(out);
	sb_release(&spec);
}

/*
 * Whether commit changes nothing but path, and its parent has path as
 * without has it. A move of the lines then leaves nothing of the commit.
 */
static bool emptied(const char *commit, const char *path,
		    const struct strbuf *without)
{
	struct strbuf names = STRBUF_INIT, range = STRBUF_INIT,
		      blob = STRBUF_INIT;
	char *parent;
	bool gone;

	sb_addf(&range, "%s^", commit);
	parent = rev(range.buf);
	if (git_out(&repo, &names, "diff", "--name-only", "-z", parent, commit,
		    NULL))
		fatal("diff --name-only");
	gone = names.len == strlen(path) + 1 && !strcmp(sb_str(&names), path);
	if (gone) {
		blob_at(parent, path, &blob);
		gone = sb_same(&blob, without);
	}
	free(parent);
	sb_release(&names);
	sb_release(&range);
	sb_release(&blob);
	return gone;
}

static void same_tree(const char *a, const char *b, const char *what)
{
	struct strbuf sa = STRBUF_INIT, sb = STRBUF_INIT;
	char *ta, *tb;

	sb_addf(&sa, "%s^{tree}", a);
	sb_addf(&sb, "%s^{tree}", b);
	ta = rev(sa.buf);
	tb = rev(sb.buf);
	if (strcmp(ta, tb))
		fatal(what);
	free(ta);
	free(tb);
	sb_release(&sa);
	sb_release(&sb);
}

/*
 * A random selection of the diff of a file in commit into m, and the
 * file as the commit has it without those lines into without. False when
 * the commit has no lines of it to select.
 */
static bool pick_lines(const char *commit, struct move_req *m,
		       struct strbuf *sel, struct strbuf *without)
{
	const char *path = qfiles[rnd_n(2)];
	struct strbuf blob = STRBUF_INIT;
	struct fdiff *fd = NULL;
	struct text t;

	cur_path = path;
	if (load_commit_diff(&repo, commit, path, NULL, &fd))
		fatal("load_commit_diff");
	if (!fd || fd->is_new || fd->is_deleted || !fdiff_line_ops(fd, NULL)) {
		fdiff_free(fd);
		free(fd);
		return false;
	}
	random_selection(fd, sel, false);
	blob_at(commit, path, &blob);
	parse_text(sb_str(&blob), blob.len, &t);
	model(&t, fd, true, without);
	text_free(&t);
	sb_release(&blob);
	fdiff_free(fd);
	free(fd);
	m->commit = commit;
	m->path = path;
	m->sel = sel->buf;
	return true;
}

/* One to two small edits of t, of one to three lines each. */
static void small_edit(struct text *t)
{
	int ops = 1 + rnd_n(2);
	char buf[64];

	while (ops--) {
		size_t at = (size_t)rnd_n((int)t->n + 1);
		int len = 1 + rnd_n(3), kind = rnd_n(20);

		if (kind < 6) {
			while (len--) {
				random_line(buf, sizeof(buf));
				text_insert(t, at, buf);
			}
		} else if (kind < 10) {
			while (len-- && at < t->n)
				text_remove(t, at);
		} else if (kind < 19) {
			while (len-- && at < t->n) {
				random_line(buf, sizeof(buf));
				free(t->lines[at]);
				t->lines[at++] = xstrdup(buf);
			}
		} else {
			t->final_eol = !t->final_eol;
		}
	}
}

/*
 * The files written anew and committed, then a series of 4 commits of small
 * edits, "series 0" to "series 3".
 */
static void reshape_series(void)
{
	char buf[64], subject[32];
	int c, f, n;

	for (f = 0; f < 2; f++) {
		struct strbuf sb = STRBUF_INIT;
		struct text t;

		memset(&t, 0, sizeof(t));
		for (n = 40 + rnd_n(60); n; n--) {
			random_line(buf, sizeof(buf));
			text_push(&t, buf);
		}
		t.final_eol = true;
		text_serialize(&t, &sb);
		if (write_file(qfiles[f], sb_str(&sb), sb.len))
			fatal("write");
		text_free(&t);
		sb_release(&sb);
	}
	if (git_quiet(&repo, "add", "-A", NULL) ||
	    git_quiet(&repo, "commit", "-q", "--allow-empty", "-m",
		      "reshape base", NULL))
		fatal("base commit");
	for (c = 0; c < 4; c++) {
		for (f = 0; f < 2; f++) {
			struct strbuf cur = STRBUF_INIT, next = STRBUF_INIT;
			struct text t;

			if (f && rnd_n(2))
				continue;
			read_file(qfiles[f], &cur);
			parse_text(sb_str(&cur), cur.len, &t);
			small_edit(&t);
			text_serialize(&t, &next);
			if (write_file(qfiles[f], sb_str(&next), next.len))
				fatal("write");
			text_free(&t);
			sb_release(&cur);
			sb_release(&next);
		}
		snprintf(subject, sizeof(subject), "series %d", c);
		if (git_quiet(&repo, "commit", "-q", "-a", "--allow-empty",
			      "-m", subject, NULL))
			fatal("series commit");
	}
}

/* Small edits of r0 and r1 in the work tree, at least one changed. */
static bool edit_files(void)
{
	bool changed = false;
	int i;

	for (i = 0; i < 2; i++) {
		struct strbuf cur = STRBUF_INIT, next = STRBUF_INIT;
		struct text t;

		if (i && changed && rnd_n(2))
			break;
		read_file(qfiles[i], &cur);
		parse_text(sb_str(&cur), cur.len, &t);
		small_edit(&t);
		text_serialize(&t, &next);
		text_free(&t);
		changed |= !sb_same(&cur, &next);
		if (write_file(qfiles[i], sb_str(&next), next.len))
			fatal("write");
		sb_release(&cur);
		sb_release(&next);
	}
	return changed;
}

/* One or two fixup! or amend! commits of the series' commits. */
static void add_fixups(void)
{
	int n = 1 + rnd_n(2), i;

	for (i = 0; i < n; i++) {
		struct strbuf msg = STRBUF_INIT;
		int c = rnd_n(4);

		if (!edit_files())
			continue;
		if (rnd_n(4))
			sb_addf(&msg, "fixup! series %d", c);
		else
			sb_addf(&msg, "amend! series %d\n\nseries %d amended",
				c, c);
		if (git_quiet(&repo, "commit", "-q", "-a", "-m", msg.buf, NULL))
			fatal("fixup commit");
		sb_release(&msg);
	}
}

/* The commit of base..HEAD with this subject, or NULL. */
static char *find_subject(const char *base, const char *subject)
{
	struct strbuf range = STRBUF_INIT, log = STRBUF_INIT;
	size_t n = strlen(subject);
	const char *p, *nl;
	char *found = NULL;

	sb_addf(&range, "%s..HEAD", base);
	if (git_out(&repo, &log, "log", "--format=%H %s", range.buf, NULL))
		fatal("log");
	for (p = sb_str(&log); *p && !found; p = *nl ? nl + 1 : nl) {
		nl = strchr(p, '\n');
		if (!nl)
			nl = p + strlen(p);
		if ((size_t)(nl - p) == 41 + n && !strncmp(p + 41, subject, n))
			found = xstrndup(p, 40);
	}
	sb_release(&range);
	sb_release(&log);
	return found;
}

/* The commit that was HEAD~i, found by its subject, or NULL. */
static char *series_at(const char *base, int i)
{
	char subject[32];

	snprintf(subject, sizeof(subject), "series %d", 3 - i);
	return find_subject(base, subject);
}

/*
 * How many commits newer than the oldest one a move changed (HEAD~k and
 * HEAD~d) left the series. The change can leave nothing of them, and the
 * rebase and git replay leave them out. Any other commit must stay, and
 * the commit itself unless gone.
 */
static int left_out(const struct op *o, int k, int d, bool gone)
{
	int i, lost = 0, oldest = k > d ? k : d;
	char *c;

	for (i = 0; i < 4; i++) {
		c = series_at(o->base, i);
		if (c) {
			free(c);
			continue;
		}
		if (i == k ? !gone :
			     i >= oldest || (o->shape == INTO && i == d))
			fatal("I12: a commit left the series");
		lost += i != k;
	}
	return lost;
}

/*
 * I11 to I13 on what o did from start to end, the series from base, which
 * had before commits. The commit was HEAD~k, dest HEAD~d.
 */
static void check(const struct op *o, const struct snap *start,
		  const struct snap *end, int before,
		  const struct strbuf *without, int k, int d)
{
	struct strbuf blob = STRBUF_INIT, log = STRBUF_INIT;
	bool moved = o->shape == INTO || o->shape == NEW;
	int now = count_since(o->base);
	int lost = 0;
	bool gone;
	char *c;

	/* the commit is left out, a drop of all of it is refused */
	gone = moved && emptied(o->m.commit, o->m.path, without);
	if (moved || o->shape == DROP)
		lost = left_out(o, k, d, gone);

	switch (o->shape) {
	case DROP:
	case INTO:
		if (now != before - gone - lost)
			fatal("I12: the series has another length");
		if (o->shape == INTO)
			same_tree("HEAD", start->head, "I12: tip tree changed");
		if (gone)
			break;
		c = series_at(o->base, k);
		if (o->shape == DROP || d < k) {
			/* the commit lost the lines */
			blob_at(c, o->m.path, &blob);
			if (!sb_same(&blob, without))
				fatal("I11: the commit is not without the lines");
		} else {
			/* an older commit has them now, and so it still */
			same_tree(c, o->m.commit, "I12: the commit's tree");
		}
		free(c);
		break;
	case NEW:
		if (now != before + 1 - gone - lost)
			fatal("I12: no new commit");
		same_tree("HEAD", start->head, "I12: tip tree changed");
		if (d <= k) {
			/* the new commit, after the commit or a newer one */
			c = find_subject(o->base, "new piece");
			if (!c)
				fatal("I12: no new commit");
			same_tree(c, o->m.dest, "I12: the new commit's tree");
			free(c);
		}
		break;
	case SQUASH:
		same_tree("HEAD", start->head, "I12: tip tree changed");
		sb_addf(&blob, "%s..HEAD", o->base);
		if (git_out(&repo, &log, "log", "--format=%s", blob.buf, NULL))
			fatal("log");
		if (strstr(sb_str(&log), "fixup! ") ||
		    strstr(sb_str(&log), "amend! "))
			fatal("I12: a fixup is left");
		break;
	case INTO_OLDER:
		same_tree("HEAD", start->head, "I12: tip tree changed");
		if (now != before - (int)o->nids)
			fatal("I12: squash into left a commit");
		break;
	case ABSORB:
		if (have_staged(&repo))
			fatal("I13: something staged");
		if (!sb_same(&start->q[0], &end->q[0]) ||
		    !sb_same(&start->q[1], &end->q[1]))
			fatal("I13: the work tree changed");
		if (now != before)
			fatal("I13: the series has another length");
		if (!o->moved != !strcmp(start->head, end->head))
			fatal("I13: the tip moved for nothing, or not at all");
		break;
	case NSHAPES:
		break;
	}
	sb_release(&blob);
	sb_release(&log);
}

bool reshape_iteration(unsigned long it, uint64_t seed)
{
	struct commit_opts co = { .message = "new piece", .quiet = true };
	char *base, *commit = NULL, *dest = NULL, *other = NULL;
	struct strbuf sel = STRBUF_INIT, without = STRBUF_INIT;
	int k, d = 0, before, rc;
	struct snap start, end;
	bool ok = true;
	struct op o;

	rng_state = seed;
	cur_iter = it;
	cur_seed = seed;
	unique_mode = rnd_n(3);
	cur_path = "(reshape)";
	memset(&o, 0, sizeof(o));
	reshape_series();
	base = rev("HEAD~4");
	o.base = base;
	o.shape = (enum shape)rnd_n(NSHAPES);
	k = 1 + rnd_n(3);
	commit = at(k);
	switch (o.shape) {
	case DROP:
		o.m.how = MOVE_DROP;
		ok = pick_lines(commit, &o.m, &sel, &without);
		break;
	case INTO:
	case NEW:
		do
			d = rnd_n(4);
		while (o.shape == INTO && d == k);
		dest = at(d);
		o.m.how = o.shape == INTO ? MOVE_INTO : MOVE_NEW;
		o.m.dest = dest;
		o.m.co = &co;
		ok = pick_lines(commit, &o.m, &sel, &without);
		break;
	case SQUASH:
		add_fixups();
		break;
	case INTO_OLDER:
		o.into = commit;
		o.nids = 1 + (size_t)rnd_n(k < 2 ? 1 : 2);
		o.ids[0] = dest = at(rnd_n(k));
		o.ids[1] = other = at(rnd_n(k));
		if (o.nids == 2 && !strcmp(o.ids[0], o.ids[1]))
			o.nids = 1;
		break;
	case ABSORB:
		ok = edit_files();
		break;
	case NSHAPES:
		break;
	}
	cur_path = shape_names[o.shape];
	if (!ok) {
		git_quiet(&repo, "reset", "-q", "--hard", NULL);
		goto out;
	}
	before = count_since(base);
	snap_take(&start);
	rc = twice(&o, &start);
	if (rc == 1)
		stopped_n[o.shape]++;
	else if (rc)
		refused_n[o.shape]++;
	else
		done_n[o.shape]++;
	if (!rc && !rebased())
		fast_n[o.shape]++;
	if (!rc) {
		snap_take(&end);
		check(&o, &start, &end, before, &without, k, d);
		snap_release(&end);
	}
	snap_release(&start);
	git_quiet(&repo, "reset", "-q", "--hard", NULL);
out:
	free(base);
	free(commit);
	free(dest);
	free(other);
	sb_release(&sel);
	sb_release(&without);
	return ok;
}

void reshape_report(void)
{
	int i;

	printf("reshape:");
	for (i = 0; i < NSHAPES; i++)
		printf("%s %s %lu (%lu without a rebase, %lu where it "
		       "refuses, %lu refused, %lu stopped)",
		       i ? "," : "", shape_names[i], done_n[i], fast_n[i],
		       only_n[i], refused_n[i], stopped_n[i]);
	printf("\n");
}
