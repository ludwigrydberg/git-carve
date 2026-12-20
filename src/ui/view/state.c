// SPDX-License-Identifier: MIT
/*
 * Loading the status and reloading what a change touched, the files, the
 * split and the Series pane.
 */
#include "ui/view/state.h"
#include "ops/ops.h"
#include "ops/ask.h"
#include "base/carvelock.h"
#include "ui/ui_int.h"
#include "shared/message.h"
#include "shared/trailers.h"
#include "ui/view/dcache.h"
#include "ui/view/sview.h"
#include "shared/rebase.h"
#include "ops/undo.h"
#include "base/config.h"
#include "base/catfile.h"
#include "base/revs.h"
#include "ui/base/msg.h"
#include "ui/view/dpload.h"
#include "ui/view/dview.h"
#include "ui/view/items.h"
#include "ui/view/scan.h"
#include "ui/view/filestat.h"

/*
 * rev as "abc1234 subject", the subject in quotes with quote, or NULL when
 * there is no such commit.
 */
char *commit_line(const char *rev, bool quote)
{
	return ask_commit(ui.r, rev, ui.head_abbrev, quote);
}

/*
 * The title, branch and HEAD from one git log, the branch from HEAD's
 * decoration ("HEAD -> main, ..." or "HEAD, ..." when detached). Before
 * the first commit it comes from git symbolic-ref.
 */
void load_head(void)
{
	char *branch = NULL, *head = NULL, *oid = repo_rev(ui.r, "HEAD");

	/*
	 * HEAD where it was keeps the title, and a branch switched outside
	 * needs F5
	 */
	if (!ui.full && *ui.head &&
	    (oid ? ui.head_oid && !strcmp(oid, ui.head_oid) : !ui.head_oid)) {
		free(oid);
		return;
	}
	free(ui.head_oid);
	ui.head_oid = oid;
	if (!ui.full && ui.head_abbrev && oid) {
		/* HEAD moved (a commit): the title without git */
		bool known;
		char *sub;
		char *b;

		b = repo_head_branch(ui.r, &known);
		sub = known ? repo_commit_subject(ui.r, oid) : NULL;

		if (sub) {
			snprintf(ui.head, sizeof(ui.head),
				 "git-carve  %s  %.*s %s", b ? b : "(detached)",
				 ui.head_abbrev, oid, sub);
			free(ui.branch);
			ui.branch = b;
			free(sub);
			return;
		}
		free(b);
	}
	repo_head_info(ui.r, &branch, &head);
	if (head)
		ui.head_abbrev = (int)strcspn(head, " ");
	snprintf(ui.head, sizeof(ui.head), "git-carve  %s  %s",
		 branch ? branch : "(detached)", head ? head : "(no commits)");
	free(ui.branch);
	ui.branch = branch;
	free(head);
}

/*
 * The commit of the Commit section, the one selected in the Series pane.
 * There is none on the work tree row or during a split. It is loaded again
 * when it changes.
 */
static void load_commit_view(void)
{
	const char *sel = ui.split.active ? NULL : sv_commit(ui.sv.sel);
	char *head = sel ? xstrdup(sel) : NULL;
	/* the distance from the tip */
	size_t pos;

	pos = ui.sv.sel - (ui.sv.own ? 1 : 0);

	if (head && ui.ccommit && !strcmp(head, ui.ccommit)) {
		free(head);
		/* the same commit, another place in the list */
		ui.cpos = pos;
		return;
	}
	cfiles_free(ui.cfiles, ui.ncfiles);
	ui.cfiles = NULL;
	ui.ncfiles = 0;
	free(ui.ccommit);
	ui.ccommit = head;
	if (!head) {
		/* on the work tree row the next commit shown is a new stop */
		ui.cpos = (size_t)-1;
		return;
	}
	if (commit_files(ui.r, head, &ui.cfiles, &ui.ncfiles))
		msg_repo_err();
	/* the same place (the commit rewritten) keeps the selection */
	if (pos != ui.cpos)
		ui.commit_changed = true;
	ui.cpos = pos;
}

/* What a split in progress has made and has left, for the status line. */
static void split_info(char *buf, size_t n)
{
	if (ui.split.replaying)
		snprintf(buf, n,
			 "done, the commits above wait to be "
			 "replayed");
	else if (ui.split.done)
		snprintf(buf, n,
			 "%d commit%s made, "
			 "nothing left",
			 ui.split.commits_made,
			 ui.split.commits_made == 1 ? "" : "s");
	else if (ui.split.removed < 0)
		/* a huge commit counts files, not lines (split_big) */
		snprintf(buf, n,
			 "%d commit%s made, "
			 "%d file%s left%s",
			 ui.split.commits_made,
			 ui.split.commits_made == 1 ? "" : "s", ui.split.added,
			 ui.split.added == 1 ? "" : "s",
			 ui.split.older	    ? " (older commit)" :
			 ui.split.in_rebase ? " (in your rebase)" :
					      "");
	else
		snprintf(buf, n,
			 "%d commit%s made, "
			 "remaining diff +%d/-%d%s",
			 ui.split.commits_made,
			 ui.split.commits_made == 1 ? "" : "s", ui.split.added,
			 ui.split.removed,
			 ui.split.older	    ? " (older commit)" :
			 ui.split.in_rebase ? " (in your rebase)" :
					      "");
}

/*
 * The status line of what is in progress (a split, your rebase, a move,
 * the commit shown), from the states load_split() loaded.
 */
static void build_status(struct status_line *s)
{
	memset(s, 0, sizeof(*s));
	if (ui.split.active) {
		snprintf(s->head, sizeof(s->head), "SPLIT");
		snprintf(s->keys, sizeof(s->keys), "%s", SPLIT_KEYS);
		split_info(s->info, sizeof(s->info));
		snprintf(s->id, sizeof(s->id), "%.7s", ui.split.orig);
		snprintf(s->subject, sizeof(s->subject), "%s",
			 ui.split.subject ? ui.split.subject : "");
	} else if (ui.rebase_stop) {
		/* where the rebase stands is HEAD, whatever commit is shown */
		char *line = commit_line("HEAD", false);
		char *subj;

		subj = line ? strchr(line, ' ') : NULL;

		if (ui.rtotal)
			snprintf(s->head, sizeof(s->head), "REBASE %d/%d",
				 ui.rstep, ui.rtotal);
		else
			snprintf(s->head, sizeof(s->head), "REBASE");
		snprintf(s->keys, sizeof(s->keys),
			 "{split}: split  "
			 "{fixup-to}: move lines");
		snprintf(s->info, sizeof(s->info),
			 "yours, stopped here; "
			 "git rebase --continue goes on");
		snprintf(s->id, sizeof(s->id), "%.*s",
			 subj ? (int)(subj - line) : 0, line ? line : "");
		snprintf(s->subject, sizeof(s->subject), "%s",
			 subj ? subj + 1 : "");
		free(line);
	} else if (ui.series.foreign_rebase) {
		snprintf(s->head, sizeof(s->head), "REBASE");
		snprintf(s->info, sizeof(s->info),
			 "in progress (not started "
			 "by git carve): finish it with git rebase --continue "
			 "/ --abort");
	} else if (ui.series.op != OP_NONE) {
		snprintf(s->head, sizeof(s->head), "%s",
			 ui.series.op == OP_FIXUP	? "FIXUP-TO" :
			 ui.series.op == OP_MOVE	? "MOVE" :
			 ui.series.op == OP_SQUASH	? "SQUASH" :
			 ui.series.op == OP_DROP_COMMIT ? "DROP" :
			 ui.series.op == OP_MOVE_COMMIT ? "MOVE COMMIT" :
							  "DEFER");
		snprintf(s->keys, sizeof(s->keys), "%s", OP_KEYS);
		if (ui.series.conflicts)
			snprintf(s->info, sizeof(s->info),
				 "%d conflicted "
				 "file%s: resolve, stage",
				 ui.series.conflicts,
				 ui.series.conflicts == 1 ? "" : "s");
		else if (ui.series.rebasing)
			snprintf(s->info, sizeof(s->info), "stopped");
		snprintf(s->id, sizeof(s->id), "%.7s",
			 ui.series.target ? ui.series.target : "?");
		snprintf(s->subject, sizeof(s->subject), "%s",
			 ui.series.subject ? ui.series.subject : "");
	}
	/* which commit of the Series pane is shown */
	if (!*s->head && ui.ccommit && sv_row_of(ui.ccommit) != (size_t)-1) {
		size_t k = sv_row_of(ui.ccommit) - (ui.sv.own ? 1 : 0);
		const char *line = ui.sv.lines[k];
		const char *sp;
		char l[32];

		sp = strchr(line, ' ');

		sv_label(k, l, sizeof(l));
		snprintf(s->head, sizeof(s->head), "%s", l);
		/* the keys of the pane in focus, which status_text draws */
		s->optional_keys = true;
		snprintf(s->id, sizeof(s->id), "%.*s",
			 sp ? (int)(sp - line) : 7, line);
		snprintf(s->subject, sizeof(s->subject), "%s",
			 sp ? sp + 1 : "");
		snprintf(s->info, sizeof(s->info), "%s",
			 trailers_what(sv_trailers(k)));
	}
}

/*
 * The files the commit being split changes. Its new files are untracked
 * now, yet the work being split, and are listed under Unstaged. They are
 * read once per split with one git, not on every reload.
 */
static void load_split_files(void)
{
	const char *orig = ui.split.active ? ui.split.orig : NULL;

	if (orig && ui.sfiles_of && !strcmp(orig, ui.sfiles_of))
		return;
	cfiles_free(ui.sfiles, ui.nsfiles);
	ui.sfiles = NULL;
	ui.nsfiles = 0;
	free(ui.sfiles_of);
	ui.sfiles_of = NULL;
	if (!orig)
		return;
	ui.sfiles_of = xstrdup(orig);
	if (commit_files(ui.r, orig, &ui.sfiles, &ui.nsfiles))
		msg_repo_err();
}

static void load_split(void)
{
	split_state_release(&ui.split);
	/* the status of a huge split counts files (SPLIT_BIG_FILES) */
	ui.r->split_big = ui.ntracked + ui.nscan > SPLIT_BIG_FILES;
	split_state_load_clean(ui.r, &ui.split, tracked_clean_now());
	series_state_release(&ui.series);
	series_state_load(ui.r, &ui.series);
	/* stopped at a commit (edit, break), not in a conflict */
	ui.rebase_stop = ui.series.foreign_rebase && !ui.series.conflicts &&
			 !ui.split.active && !staged_any();
	ui.rstep = ui.rtotal = 0;
	if (ui.series.foreign_rebase)
		rebase_step(ui.r, &ui.rstep, &ui.rtotal);
	load_commit_view();
	load_split_files();
	/* the Series pane goes when it has no rows */
	if (ui.active == P_SERIES && !series_mode())
		ui.active = P_FILES;
	build_status(&ui.st);
}

/* What reload_from reads again. */
enum reload_how {
	RL_VIEW, /* not the work tree's status (a Series commit shown) */
	RL_ALL,	 /* everything */
	RL_PATH, /* only the status of one path, whose index entry changed */
};

/* A status letter that can make the path one half of a rename. */
static bool rename_letters(const struct file_status *f)
{
	return f->x == 'A' || f->x == 'D' || f->y == 'A' || f->y == 'D' ||
	       f->y == '?';
}

/*
 * With nothing staged and no conflict the index's tree is HEAD's, and
 * stays HEAD's while the index file does. Undo's after-state then needs no
 * write-tree.
 */
static void index_tree_known(void)
{
	size_t i;

	free(ui.r->ix_tree);
	free(ui.r->ix_tree_stamp);
	ui.r->ix_tree = ui.r->ix_tree_stamp = NULL;
	for (i = 0; i < ui.ntracked; i++)
		if (ui.tracked[i].unmerged ||
		    (ui.tracked[i].x != ' ' && ui.tracked[i].x != '?'))
			return;
	if (!ui.status_stamp)
		return;
	ui.r->ix_tree = repo_rev(ui.r, "HEAD^{tree}");
	if (ui.r->ix_tree)
		ui.r->ix_tree_stamp = xstrdup(ui.status_stamp);
}

/* No tracked changes at all, from the status read, or -1 to ask git. */
int tracked_clean_now(void)
{
	size_t i;

	if (!ui.status_stamp || !status_still())
		return -1;
	for (i = 0; i < ui.ntracked; i++)
		if (ui.tracked[i].unmerged || ui.tracked[i].x != ' ' ||
		    (ui.tracked[i].y != ' ' && ui.tracked[i].y != '?'))
			return 0;
	return 1;
}

/* Anything staged, from the status read while it holds, else from git. */
bool staged_any(void)
{
	size_t i;

	if (!ui.status_stamp || !status_still())
		return have_staged(ui.r);
	for (i = 0; i < ui.ntracked; i++)
		if (ui.tracked[i].unmerged ||
		    (ui.tracked[i].x != ' ' && ui.tracked[i].x != '?'))
			return true;
	return false;
}

int flush_undo(void)
{
	bool st = status_still(), dc = dcache_holds(), took = false;
	int rc;

	/* the entries wait for the next pause while another carve works */
	if (undo_queued(ui.r)) {
		if (carve_lock(ui.r, "undo")) {
			sb_reset(&ui.r->err);
			return 0;
		}
		took = true;
	}
	rc = undo_flush(ui.r);
	if (took)
		carve_unlock(ui.r);

	if (st)
		status_restamp();
	if (dc)
		dcache_restamp();
	return rc;
}

/*
 * For RL_PATH, load path's diffs and replace its entry in ui.tracked by
 * its status now. That is what the two diffs say, the staged one for the
 * index and the unstaged one for the work tree, else git status. The
 * renames found before stay valid unless path is or was a candidate.
 */
static int reload_path_status(const char *path)
{
	struct file_status *fresh = NULL, *old = NULL;
	size_t nfresh = 0, nold = 0, i;
	bool cand = false;
	char x, y;

	/* the entry's letters are from before the command, no hints */
	ui.status_stale = true;
	dp_load(&ui.dp[0], path, false);
	dp_load(&ui.dp[1], path, true);
	ui.status_stale = false;
	x = ui.dp[1].letter;
	y = ui.dp[0].letter;
	/*
	 * Staged as deleted, the unstaged diff may be of an untracked file
	 * of that name, which git status lists apart.
	 */
	if (x && y && x != 'D') {
		if (x != ' ' || y != ' ') {
			fresh = xcalloc(1, sizeof(*fresh));
			fresh->path = xstrdup(path);
			fresh->x = x;
			fresh->y = y;
			nfresh = 1;
		}
	} else if (load_status_paths(ui.r, &path, 1, &fresh, &nfresh)) {
		return -1;
	}
	for (i = 0; i < nfresh; i++)
		cand |= rename_letters(&fresh[i]);
	ui.ntracked = status_splice(&ui.tracked, ui.ntracked, &path, 1, fresh,
				    nfresh, &old, &nold);
	for (i = 0; i < nold; i++)
		cand |= rename_letters(&old[i]);
	/* a new file unstaged (A before, nothing now) is untracked again */
	newly_untracked(old, nold);
	free_status(old, nold);
	ui.keep_renames = !cand;
	return 0;
}

/*
 * After a commit of everything staged on a huge change set. The work
 * tree's side of every file is as it was, and the staged side is empty
 * once HEAD's tree is the index's. git diff-index --cached --quiet tells
 * that without refreshing 15,000 stat-dirty entries, in 0.06 s instead of
 * a 1.5 s status. The new list is the old one without the staged side.
 * False, and nothing changed, when the commit left something staged, as a
 * hook can.
 */
static bool after_commit_status(const struct file_status *was, size_t n)
{
	struct file_status *v;
	size_t i, k = 0;

	ui.after_commit = false;
	if (n <= AFTER_COMMIT_FILES || have_staged(ui.r))
		return false;
	v = xcalloc(n + 1, sizeof(*v));
	for (i = 0; i < n; i++) {
		const struct file_status *f = &was[i];

		/* committed entirely, or a conflict (none can be committed) */
		if (!f->unmerged && (f->y == ' ' || f->y == '?'))
			continue;
		memset(&v[k], 0, sizeof(v[k]));
		v[k].path = xstrdup(f->path);
		v[k].x = ' ';
		v[k].y = f->y;
		v[k].unmerged = f->unmerged;
		v[k].from_y = f->from_y ? xstrdup(f->from_y) : NULL;
		k++;
	}
	ui.tracked = v;
	ui.ntracked = k;
	return true;
}

/*
 * After a split of HEAD in a big change set the status is the commit's
 * files, without the git status that hashes them all (split_start_status).
 */
static bool after_split_status(void)
{
	struct file_status *v;
	size_t n;

	ui.after_split = false;
	if (split_start_status(ui.r, &v, &n))
		return false;
	if (n <= AFTER_COMMIT_FILES) {
		free_status(v, n);
		return false;
	}
	ui.tracked = v;
	ui.ntracked = n;
	return true;
}

/*
 * After an operation that said what it changed (status_paths) the status
 * is what it was with the status of those paths now, and the untracked
 * files are as they were.
 */
static bool paths_status(const struct file_status *was, size_t n)
{
	struct file_status *v, *fresh = NULL, *old = NULL;
	const struct argv *p = &ui.r->status_paths;
	size_t nfresh = 0, nold = 0, i;
	bool cand = false;

	if (!ui.r->status_paths_set)
		return false;
	if (p->n && load_status_paths(ui.r, (const char *const *)p->v, p->n,
				      &fresh, &nfresh))
		return false;
	v = xcalloc(n + 1, sizeof(*v));
	for (i = 0; i < n; i++) {
		v[i] = was[i];
		v[i].path = xstrdup(was[i].path);
		v[i].from_x = was[i].from_x ? xstrdup(was[i].from_x) : NULL;
		v[i].from_y = was[i].from_y ? xstrdup(was[i].from_y) : NULL;
	}
	for (i = 0; i < nfresh; i++)
		cand |= rename_letters(&fresh[i]);
	ui.ntracked = status_splice(&v, n, (const char *const *)p->v, p->n,
				    fresh, nfresh, &old, &nold);
	ui.tracked = v;
	for (i = 0; i < nold; i++)
		cand |= rename_letters(&old[i]);
	free_status(old, nold);
	ui.keep_renames = !cand;
	ui.skip_scan = true;
	return true;
}

/*
 * The status that follows from what was just done, without git, when it
 * can. Each shortcut is good for the next reload only.
 */
static bool status_known(const struct file_status *before, size_t n)
{
	bool known = paths_status(before, n) ||
		     (ui.after_commit && after_commit_status(before, n)) ||
		     (ui.after_split && after_split_status());

	ui.after_commit = ui.after_split = false;
	ui.r->status_paths_set = false;
	return known;
}

/*
 * What the message pane shows. The message of the commit shown, read
 * through the running cat-file once per commit, else the one being
 * written.
 */
const struct strbuf *pane_message(void)
{
	if (!ui.ccommit)
		return &ui.draft;
	if (!ui.cmsg_of || strcmp(ui.cmsg_of, ui.ccommit)) {
		sb_reset(&ui.cmsg);
		if (repo_commit_message(ui.r, ui.ccommit, &ui.cmsg))
			sb_reset(&ui.cmsg);
		free(ui.cmsg_of);
		ui.cmsg_of = xstrdup(ui.ccommit);
		ui.draft_top = 0;
	}
	return &ui.cmsg;
}

/* The commit message being written, from its file (no git). */
void load_draft(void)
{
	sb_reset(&ui.draft);
	if (draft_read(ui.r, &ui.draft))
		sb_reset(&ui.draft);
	ui.draft_cc = draft_comment_char(ui.r);
	ui.draft_top = 0;
}

/*
 * The Files cursor at the first load: on the unstaged changes (conflicts
 * too), else the staged ones, for their diff to show at once.
 */
static void start_row(void)
{
	enum sec sec = SEC_UNSTAGED;
	size_t *v = NULL;

	if (ui.placed)
		return;
	ui.placed = true;
	if (!section_files(SEC_UNSTAGED, false, &v)) {
		free(v);
		v = NULL;
		sec = SEC_STAGED;
		if (!section_files(SEC_STAGED, false, &v)) {
			free(v);
			return;
		}
	}
	free(v);
	if (section_row(sec, false) != (size_t)-1)
		ui.fcur = section_row(sec, false);
}

/*
 * Reload (how says what), keeping the selected path (in the same section
 * if possible) and the diff cursors.
 */
static void reload_from(enum reload_how how)
{
	char *keep = ui.path ? xstrdup(ui.path) : NULL;
	bool status = how == RL_ALL, same;
	enum sec keep_sec = path_sec();
	/*
	 * after a whole file was staged or unstaged the cursor stays in
	 * its section, at the same place in it (the next file)
	 */
	bool stay = ui.stay_in_section;
	struct file_status *before;
	size_t found = (size_t)-1;
	size_t other = (size_t)-1;
	size_t old = ui.fcur;
	bool sec_untracked;
	enum sec sec_was;
	size_t nbefore;
	/* on a section's row, back there while it exists */
	bool on_sec;
	size_t k;
	on_sec = item_is_section(ui.fcur);
	sec_was = on_sec ? ui.items[ui.fcur].sec : SEC_STAGED;
	sec_untracked = on_sec && ui.items[ui.fcur].untracked;

	enum sec cur_sec = ui.fcur < ui.nitems ? ui.items[ui.fcur].sec :
						 SEC_STAGED;
	bool cur_untr = ui.fcur < ui.nitems && ui.items[ui.fcur].untracked;
	size_t sec_at = section_row(cur_sec, cur_untr);
	size_t sec_off =
		sec_at != (size_t)-1 && ui.fcur > sec_at ? ui.fcur - sec_at : 0;

	/* the diffs may have changed, search them again */
	ui.hits_valid = false;
	load_draft();
	if (how == RL_PATH && reload_path_status(keep)) {
		msg_repo_err();
		status = true;
	}
	if (status) {
		/*
		 * after F5 the configuration is read as it is now, when it
		 * is asked for
		 */
		if (ui.full) {
			repo_config_drop(ui.r);
			read_view_config();
		}
		before = ui.tracked;
		nbefore = ui.ntracked;
		ui.tracked = NULL;
		ui.ntracked = 0;
		/* tracked changes now, untracked ones from the last scan */
		/* after the status, which may write the refreshed index */
		if (!status_known(before, nbefore) &&
		    load_status_mode(ui.r, false, &ui.tracked, &ui.ntracked)) {
			msg_repo_err();
			free(ui.status_stamp);
			ui.status_stamp = NULL;
			/* the files as they were, not none (git gone) */
			ui.tracked = before;
			ui.ntracked = nbefore;
		} else {
			status_restamp();
			newly_untracked(before, nbefore);
			free_status(before, nbefore);
		}
		index_tree_known();
		/*
		 * HEAD may have moved, and the title and the Series pane
		 * with it
		 */
		load_head();
		sv_refresh(ui.full);
		sv_follow(ui.ntracked > 0);
	}
	/* first, since the Commit section needs to know where HEAD is */
	if (how != RL_PATH || status)
		load_split();
	merge_status();

	for (k = 0; keep && k < ui.nitems; k++) {
		if (ui.items[k].header || strcmp(item_path(k), keep))
			continue;
		if (ui.items[k].sec == keep_sec)
			found = k;
		else if (other == (size_t)-1)
			other = k;
	}
	ui.stay_in_section = false;
	ui.freveal = true;
	if (on_sec && section_row(sec_was, sec_untracked) != (size_t)-1)
		ui.fcur = section_row(sec_was, sec_untracked);
	else if (found != (size_t)-1)
		ui.fcur = found;
	else if (stay && sec_off &&
		 section_row(cur_sec, cur_untr) != (size_t)-1)
		ui.fcur = stay_place(section_row(cur_sec, cur_untr), sec_off);
	else if (other != (size_t)-1 && !stay)
		ui.fcur = other;
	else
		ui.fcur = old;
	start_row();
	if (!on_sec || !item_is_section(ui.fcur))
		fcur_on_file();
	if (ui.commit_changed) {
		/* another commit shown (a stop, J / K): its first file */
		ui.commit_changed = false;
		if (ui.ncfiles) {
			ui.fcur = 0;
			fcur_on_file();
			ui.ftop = 0;
			/*
			 * When zoomed, stay in the diff to read the next
			 * commit's. Otherwise go to the Files pane, unless
			 * the Series pane is where the cursor moves.
			 */
			if (ui.lay.zoom)
				ui.active = P_UNSTAGED;
			else if (ui.active != P_SERIES)
				ui.active = P_FILES;
			free(keep);
			keep = NULL;
		}
	}
	select_item();
	same = keep && ui.path && !strcmp(keep, ui.path);
	if (!same)
		dview_leave();
	ui.dp[0].ranging = ui.dp[1].ranging = false;
	/*
	 * The diff cache forgets that file, or starts anew after anything
	 * else, before the diffs are shown from it (F5 after an edit it
	 * missed).
	 */
	if (how == RL_PATH && !status) {
		dcache_forget(keep);
		ui.dc_vouched = true;
		status_restamp();
	} else if (status) {
		dcache_drop();
	}
	/* RL_PATH loaded the diffs of the path already */
	if (!(how == RL_PATH && !status && same)) {
		dp_load(&ui.dp[0], ui.path, false);
		dp_load(&ui.dp[1], ui.path, true);
	}
	/* a commit leaves the untracked files as they were */
	if (status && !ui.skip_scan)
		start_scan();
	ui.full = ui.skip_scan = false;
	free(keep);
}

void reload(void)
{
	reload_from(RL_ALL);
}

void reload_full(void)
{
	ui.full = true;
	reload_from(RL_ALL);
}

/*
 * Only the index entry of path changed. HEAD, refs, the operation in
 * progress and the untracked files are as they were, and its status and
 * diffs are all there is to read again. That does not hold while a rebase
 * or a conflict is in progress, whose state follows the index, or when
 * path is a rename with two paths.
 */
void reload_path(const char *path)
{
	const struct file_status *f = cur_fs();

	if (!path || !ui.path || strcmp(path, ui.path) || ui.path_commit ||
	    ui.series.op != OP_NONE || ui.series.foreign_rebase ||
	    ui.series.conflicts ||
	    (f && (f->unmerged || f->from_x || f->from_y))) {
		reload();
		return;
	}
	reload_from(RL_PATH);
}

/* The Series pane's cursor settled on another row. Show it. */
void sv_show(void)
{
	ui.sv.stale = false;
	ui.diff_stale = false;
	reload_from(RL_VIEW);
}

/* The configuration of what is shown, read at the start and again on F5. */
void read_view_config(void)
{
	struct repo *r = ui.r;
	const char *ws, *u;

	ui.cfg.tabw = (int)repo_config_range(r, "carve.tabWidth", 8, 1, 16);
	diff_limits_load(r, &ui.cfg.lim);
	/* git's defaults, and "-name" turns one off, as in git */
	ws = repo_config(r, "core.whitespace");
	ui.cfg.ws_trailing = !(ws && (strstr(ws, "-trailing-space") ||
				      strstr(ws, "-blank-at-eol")));
	ui.cfg.ws_space_tab = !(ws && strstr(ws, "-space-before-tab"));
	ui.cfg.ascii_lines = repo_config_bool(r, "carve.asciiLines", false);
	u = repo_config(r, "carve.colors");
	ui.cfg.colors256 = u && !strcmp(u, "256");
	ui.lay.narrow_width =
		(int)repo_config_range(r, "carve.narrowWidth", 100, 0, 10000);
	u = repo_config(r, "carve.layout");
	ui.lay.one = !u || strcmp(u, "two");
	ui.untracked_async = untracked_wanted(r);
}
