// SPDX-License-Identifier: MIT
/* The main loop, reading keys and starting up. */
#include "ui/ui.h"
#include "ui/ui_int.h"
#include "ui/dcache.h"
#include "ui/draw.h"
#include "ui/state.h"
#include "ui/sview.h"
#include "ui/term.h"
#include "ops/gc.h"
#include "shared/message.h"
#include "shared/opstate.h"
#include "change/rename.h"
#include "ops/undo.h"
#include "base/spawn.h"
#include "base/config.h"
#include "base/revs.h"
#include "read/diffload.h"
#include "ui/text.h"
#include "ui/frame.h"
#include "ui/layout.h"
#include "ui/msgbox.h"
#include "ui/panes/seriespane.h"
#include "ui/actions/act_search.h"
#include "ui/msg.h"
#include "ui/nav.h"
#include "ui/actions/act_table.h"
#include "ui/conflictview.h"
#include "ui/dpload.h"
#include "ui/scan.h"

static bool resize_key(int c);

struct ui ui;

/*
 * The undo entries of line keys are written once the keys pause this long.
 * At typing speed that is one write for several keys, not one per key. Any
 * other command, a child process and quitting write them first.
 */
#define UNDO_PAUSE_MS 1000

static long long now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/*
 * Wait for a key. While background work is pending, wake up regularly
 * to collect it and redraw only when something changed.
 */
#define SETTLE_MS 150

/* "idle" or "busy" to GIT_CARVE_IDLE, when that changes */
static void note_idle(bool idle)
{
	FILE *f;

	if (!ui.idle_file || ui.idle == idle)
		return;
	ui.idle = idle;
	f = fopen(ui.idle_file, "a");
	if (f) {
		fputs(idle ? "idle\n" : "busy\n", f);
		fclose(f);
	}
}

/*
 * Before getch() blocks with nothing pending: idle, unless a key is already
 * waiting (keys sent in one write are one step). Then getch() waits again
 * as wait says.
 */
static void note_wait(int wait)
{
	int c;

	if (!ui.idle_file)
		return;
	timeout(0);
	c = getch();
	timeout(wait);
	if (c != ERR)
		ungetch(c);
	else
		note_idle(true);
}

int user_key(void)
{
	int c;

	note_wait(-1);
	c = getch();
	note_idle(false);
	return c;
}

static int next_key(void)
{
	static long long key_at;
	long long undo_wait;
	int c, wait;

	for (;;) {
		undo_wait = !undo_queued(ui.r) ?
				    -1 :
				    key_at + UNDO_PAUSE_MS - now_ms();
		if (undo_queued(ui.r) && undo_wait < 1)
			undo_wait = 1;
		/*
		 * settled when no key came for SETTLE_MS. A held key
		 * repeats faster (macOS's default is 11 a second), and
		 * nothing loads meanwhile.
		 */
		wait = ui.diff_stale || ui.sv.stale	   ? SETTLE_MS :
		       bg_running(&ui.bg) || dcache_busy() ? 50 :
		       undo_wait > 0			   ? (int)undo_wait :
		       dcache_wanted()			   ? 300 :
							     -1;
		timeout(wait);
		/* nothing pending, only a key wakes us */
		if (wait < 0)
			note_wait(wait);
		c = getch();
		if (want_stop) {
			/*
			 * Ctrl-Z gives the terminal back and stops, and fg
			 * draws again
			 */
			want_stop = 0;
			suspend_curses();
			raise(SIGTSTP);
			resume_curses();
			draw();
			if (c == ERR)
				continue;
		}
		if (c != ERR) {
			note_idle(false);
			key_at = now_ms();
			break;
		}
		if (ui.sv.stale) {
			/*
			 * the Series pane cursor has settled, show its
			 * commit
			 */
			sv_show();
			draw();
		}
		if (ui.diff_stale) {
			/* no key for a moment, the cursor has settled */
			diffs_load();
			draw();
		}
		if (undo_queued(ui.r) && now_ms() - key_at >= UNDO_PAUSE_MS) {
			/* the keys paused, write the undo entries kept back */
			if (flush_undo()) {
				set_msg(true, UNDO_FAILED_MSG,
					sb_str(&ui.r->err));
				draw();
			}
		}
		if (bg_running(&ui.bg) && bg_pump(&ui.bg) != 0) {
			scan_done();
			draw();
		}
		/* nothing else to do, fill the diff cache in the background */
		if (!ui.diff_stale && !ui.sv.stale && !undo_queued(ui.r) &&
		    (dcache_busy() || dcache_wanted())) {
			bool was_busy = dcache_busy();

			dcache_idle();
			/* the view of all files shows the diffs it now has */
			if (ui.all_files && was_busy && !dcache_busy())
				draw();
		}
	}
	timeout(-1);
	return c;
}

static void cleanup(void)
{
	size_t i;

	if (undo_flush(ui.r))
		fprintf(stderr, "git-carve: " UNDO_FAILED_MSG "\n",
			sb_str(&ui.r->err));
	bg_stop(&ui.bg);
	dcache_drop();
	free(ui.status_stamp);
	free_status(ui.fs, ui.nfs);
	free_status(ui.tracked, ui.ntracked);
	free_renames(ui.rv, ui.nrv);
	free_status(ui.scan, ui.nscan);
	free(ui.items);
	free(ui.path);
	free(ui.head_oid);
	free(ui.upstream);
	free(ui.scan_ix_stamp);
	free(ui.upstream_for);
	free(ui.branch);
	split_state_release(&ui.split);
	series_state_release(&ui.series);
	cfiles_free(ui.cfiles, ui.ncfiles);
	cfiles_free(ui.sfiles, ui.nsfiles);
	free(ui.sfiles_of);
	free(ui.filter);
	free(ui.ccommit);
	free(ui.cmsg_of);
	sb_release(&ui.cmsg);
	sb_release(&ui.draft);
	free(ui.search);
	for (i = 0; i < ui.cfg.nskip; i++)
		free(ui.cfg.skip[i]);
	free(ui.cfg.skip);
	free(ui.force_path);
	free(ui.stopped_path);
	hits_clear();
	cnums_free();
	sv_release();
	dp_clear(&ui.dp[0]);
	dp_clear(&ui.dp[1]);
	free(ui.dp[0].rows);
	free(ui.dp[1].rows);
	memset(&ui, 0, sizeof(ui));
}

static bool is_move_key(int c)
{
	switch (key_action(&ui.keys, c)) {
	case ACT_DOWN:
	case ACT_UP:
	case ACT_PAGE_DOWN:
	case ACT_PAGE_UP:
	case ACT_TOP:
	case ACT_BOTTOM:
	case ACT_HALF_DOWN:
	case ACT_HALF_UP:
		return true;
	default:
		return c == KEY_DOWN || c == KEY_UP;
	}
}

static bool handle_key(int c)
{
	enum action act;

	if (c == KEY_RESIZE)
		return true;
	if (ui.lay.resizing && resize_key(c))
		return true;
	/*
	 * The key that stopped a load is read after it. Esc was only to
	 * stop it, not to clear the filter, the range or the marks.
	 */
	if (ui.stopped_by_key) {
		ui.stopped_by_key = false;
		if (c == 27)
			return true;
	}
	/* moving through the series (J, K, in its pane) leaves it for later */
	if (ui.sv.stale && !(ui.active == P_SERIES && is_move_key(c)) &&
	    key_action(&ui.keys, c) != ACT_NEXT_COMMIT &&
	    key_action(&ui.keys, c) != ACT_PREV_COMMIT)
		sv_show();
	/*
	 * moving through the files or the series loads the diffs once it
	 * settles
	 */
	if (ui.diff_stale &&
	    !((ui.active == P_FILES || ui.active == P_SERIES) &&
	      is_move_key(c)))
		diffs_load();
	act = key_action(&ui.keys, c);
	ui.cur_act = act;
	if (act == ACT_PREFIX) {
		/* the second key of a sequence such as gg */
		struct strbuf hint = STRBUF_INIT;
		char first[16];
		int c2;

		snprintf(first, sizeof(first), "%s", key_label(c));
		keymap_seq_hint(&ui.keys, c, &hint);
		set_msg(false, "%s", hint.buf);
		sb_release(&hint);
		draw();
		c2 = next_key();
		set_msg(false, "%s", "");
		if (c2 == 27 || c2 == KEY_RESIZE)
			return true;
		act = key_seq_action(&ui.keys, c, c2);
		ui.cur_act = act;
		if (act == ACT_NONE) {
			set_miss("no key %s%s", first, key_label(c2));
			return true;
		}
	}
	return handle_action(act, c) && !ui.help_quit;
}

/*
 * Do what an action does, with its undo entry. c is the key pressed for
 * it, or 0. Returns false to quit.
 */

/*
 * The key map, the defaults plus carve.keys.* from git config. Problems go
 * to warn, one line each.
 */
static void load_keys(struct repo *r, struct keymap *km, struct strbuf *warn)
{
	struct strbuf cfg = STRBUF_INIT;

	keymap_defaults(km);
	repo_config_all(r, "carve.keys.", false, &cfg);
	keymap_apply(km, sb_str(&cfg), warn);
	sb_release(&cfg);
}

int ui_print_keys(struct repo *r)
{
	struct strbuf warn = STRBUF_INIT, keys = STRBUF_INIT,
		      help = STRBUF_INIT;
	struct keymap km;
	int a;

	load_keys(r, &km, &warn);
	printf("%-20s %-18s %s\n", "ACTION", "KEYS", "DESCRIPTION");
	for (a = 1; a < NACTIONS; a++) {
		if (!*actions[a].name)
			continue; /* ACT_PREFIX */
		sb_reset(&keys);
		sb_reset(&help);
		keymap_describe(&km, (enum action)a, &keys);
		keys_subst(&km, actions[a].help, &help, false);
		printf("%-20s %-18s %s\n", actions[a].name, keys.buf,
		       sb_str(&help));
	}
	printf("\nChange a binding with: git config carve.keys.<action> "
	       "'<key> [<key>...]'\n(keys like x, Space, Enter, Tab, Esc, "
	       "Ctrl-X, F5, PgDn, Up, sequences like gg; 'none' unbinds)\n");
	if (warn.len)
		fprintf(stderr, "%s", warn.buf);
	sb_release(&warn);
	sb_release(&keys);
	sb_release(&help);
	return 0;
}

/*
 * carve.skipDiff, patterns of files whose diff is not loaded. Unset, it is
 * the tag files editors and code browsers generate. An empty value clears
 * the list up to there, as for git's options with several values.
 */
static void load_skip(struct repo *r)
{
	static const char *const defaults[] = {
		"tags",	 "TAGS",   "cscope.out", "cscope.*.out",
		"GTAGS", "GRTAGS", "GPATH",
	};
	struct strbuf out = STRBUF_INIT;
	const char *pos, *end, *l;
	size_t len, alloc = 0, i;

	for (i = 0; i < ui.cfg.nskip; i++)
		free(ui.cfg.skip[i]);
	free(ui.cfg.skip);
	ui.cfg.skip = NULL;
	ui.cfg.nskip = 0;
	if (!repo_config_all(r, "carve.skipDiff", true, &out)) {
		for (i = 0; i < ARRAY_SIZE(defaults); i++) {
			ALLOC_GROW(ui.cfg.skip, ui.cfg.nskip + 1, alloc);
			ui.cfg.skip[ui.cfg.nskip++] = xstrdup(defaults[i]);
		}
		return;
	}
	pos = sb_str(&out);
	end = pos + out.len;
	while ((l = next_line(&pos, end, &len))) {
		if (!len) {
			while (ui.cfg.nskip)
				free(ui.cfg.skip[--ui.cfg.nskip]);
			continue;
		}
		ALLOC_GROW(ui.cfg.skip, ui.cfg.nskip + 1, alloc);
		ui.cfg.skip[ui.cfg.nskip++] = xstrndup(l, len);
	}
	sb_release(&out);
}

/* The configuration of what is shown, read at the start and again on F5. */
void read_view_config(void)
{
	struct repo *r = ui.r;
	const char *ws, *u;

	ui.cfg.tabw = (int)repo_config_int(r, "carve.tabWidth", 8);
	if (ui.cfg.tabw < 1 || ui.cfg.tabw > 16)
		ui.cfg.tabw = 8;
	ui.cfg.diff_limit = repo_config_int(r, "carve.diffLimit", 100000);
	ui.cfg.max_file_size =
		repo_config_int(r, "carve.maxFileSize", 5L << 20);
	load_skip(r);
	/* git's defaults, and "-name" turns one off, as in git */
	ws = repo_config(r, "core.whitespace");
	ui.cfg.ws_trailing = !(ws && (strstr(ws, "-trailing-space") ||
				      strstr(ws, "-blank-at-eol")));
	ui.cfg.ws_space_tab = !(ws && strstr(ws, "-space-before-tab"));
	ui.cfg.ascii_lines = repo_config_bool(r, "carve.asciiLines", false);
	u = repo_config(r, "carve.colors");
	ui.cfg.colors256 = u && !strcmp(u, "256");
	ui.lay.narrow_width = (int)repo_config_int(r, "carve.narrowWidth", 100);
	u = repo_config(r, "carve.layout");
	ui.lay.one = !u || strcmp(u, "two");
	/* async, the default, scans in the background, and no never scans */
	u = repo_config(r, "carve.untrackedFiles");
	ui.untracked_async = !u || strcmp(u, "no");
}

/*
 * After Ctrl-W the movement keys move the dividers and the pane keys pick
 * the pane whose divider moves. = puts the default layout back. Enter, Esc
 * or Ctrl-W again end it, and any other key ends it and does its own work.
 */
static bool resize_key(int c)
{
	bool lists = ui.active == P_SERIES || ui.active == P_FILES;
	enum action act = key_action(&ui.keys, c);
	int d = 0;

	if (act == ACT_NEXT_PANE || act == ACT_PREV_PANE)
		return false;
	if (c == '\n' || c == '\r' || c == KEY_ENTER || c == 27 ||
	    act == ACT_RESIZE || act == ACT_QUIT) {
		ui.lay.resizing = false;
		return true;
	}
	if (c == '=') {
		ui.lay.want_left_w = ui.lay.want_series_h = 0;
		ui.lay.want_list_h = ui.lay.want_top_h = 0;
		set_msg(false, "the default layout");
		return true;
	}
	if (act == ACT_SCROLL_LEFT || act == ACT_SCROLL_RIGHT) {
		if (ui.lay.stacked) {
			set_msg(false, "the panes are stacked: {down} / {up} "
				       "move the dividers");
			return true;
		}
		/* the frames' width without the column they share */
		ui.lay.want_left_w = ui.lay.box[P_FILES].w - 1 +
				     (act == ACT_SCROLL_RIGHT ? 2 : -2);
		return true;
	}
	if (act == ACT_DOWN)
		d = 1;
	else if (act == ACT_UP)
		d = -1;
	if (!d) {
		/* not a resize key, back to work */
		ui.lay.resizing = false;
		return false;
	}
	if (!lists) {
		int top = ui.lay.box[P_UNSTAGED].h;

		/* the rows below the frame's top line */
		ui.lay.want_top_h = (top ? top - 1 : 0) + d;
	} else if (ui.active == P_SERIES || !ui.lay.stacked) {
		if (!ui.lay.series_h) {
			set_msg(false, "the Series pane is hidden");
			return true;
		}
		ui.lay.want_series_h = ui.lay.box[P_SERIES].h + d;
	} else {
		/*
		 * stacked, Files moves the divider between the lists and
		 * the diffs
		 */
		ui.lay.want_list_h =
			ui.lay.box[P_SERIES].h + ui.lay.box[P_FILES].h + d;
	}
	return true;
}

/*
 * At startup, what an interrupted operation left behind is cleaned up
 * after asking (carve_gc), and a kept snapshot of the work tree is named.
 */
static void offer_cleanup(void)
{
	struct strbuf out = STRBUF_INIT;

	if (gc_leftovers(ui.r)) {
		draw();
		if (confirm("An interrupted operation left files behind. Clean "
			    "them up? [y/N] ")) {
			if (carve_gc(ui.r, true, &out))
				msg_repo_err();
			else
				set_msg(false, "cleaned up");
			reload();
		}
	}
	if (gc_snapshot_kept(ui.r))
		set_warn("an interrupted move kept a snapshot of your work "
			 "tree: git stash apply " WT_REF " brings it back, "
			 "git update-ref -d " WT_REF " drops it");
	sb_release(&out);
}

/*
 * The pane git carve starts in (carve.startPane), once the first screen is
 * loaded. Files when the one asked for is not there: the Series pane
 * hidden or without commits, the Message pane hidden, no file to diff.
 */
static int start_pane(void)
{
	const char *p = repo_config(ui.r, "carve.startPane");

	if (!p || !strcmp(p, "files"))
		return P_FILES;
	if (!strcmp(p, "series"))
		return series_mode() && !ui.series_hidden ? P_SERIES : P_FILES;
	if (!strcmp(p, "message"))
		return ui.lay.msg_on ? P_MESSAGE : P_FILES;
	if (!strcmp(p, "diff")) {
		if (!ui.path)
			return P_FILES;
		/* the diff of the cursor's section, as Files shows it */
		return one_side() ? P_STAGED : P_UNSTAGED;
	}
	set_warn("carve.startPane = %s is not files, diff, series or message",
		 p);
	return P_FILES;
}

/*
 * The gits of the first screen that need no answer of another run side by
 * side with git status, the slowest of them.
 */
static void prefetch_first_screen(struct repo *r)
{
	struct argv a = ARGV_INIT;

	status_args(&a, false);
	repo_prefetch(r, &a);
	argv_clear(&a);
	repo_prefetch_startup(r);
}

int ui_main(struct repo *r, const char *range)
{
	int c;

	memset(&ui, 0, sizeof(ui));
	ui.r = r;
	ui.idle_file = getenv("GIT_CARVE_IDLE");
	if (ui.idle_file && !*ui.idle_file)
		ui.idle_file = NULL;
	/*
	 * the undo entries of stage and unstage are written when the keys
	 * pause
	 */
	r->undo_defer = true;
	prefetch_first_screen(r);
	/*
	 * the Series pane shows your series, and a bad range is reported
	 * first. The title comes first, since it knows the branch the
	 * upstream belongs to.
	 */
	load_head();
	if (sv_open(r, range))
		return -1;
	ui.sv.fresh = true; /* no second look at the tip on the first reload */
	if (!isatty(0) || !isatty(1)) {
		sv_release();
		return repo_err(r, "git carve needs a terminal");
	}
	setlocale(LC_ALL, "");
	r->tty = true;
	ui.cfg.utf8 = !strcmp(nl_langinfo(CODESET), "UTF-8");
	read_view_config();
	ui.signoff = config_signoff(r);
	ui.dopts = (struct diff_opts)DIFF_OPTS_INIT;
	/*
	 * before initscr, which keeps ncurses from installing its own
	 * handler
	 */
	set_tstp(true);
	if (!initscr())
		return repo_err(r, "cannot initialize the terminal");
	cbreak();
	/*
	 * no XON/XOFF flow control, which frees Ctrl-S and Ctrl-Q for
	 * bindings
	 */
	{
		struct termios t;

		if (!tcgetattr(0, &t)) {
			t.c_iflag &= ~(tcflag_t)IXON;
#ifdef VDSUSP
			/*
			 * Ctrl-Y is "delayed suspend" on BSD and macOS,
			 * and a key here
			 */
			t.c_cc[VDSUSP] = _POSIX_VDISABLE;
#endif
			tcsetattr(0, TCSANOW, &t);
			def_prog_mode();
		}
	}
	noecho();
	nonl();
	keypad(stdscr, TRUE);
	curs_set(0);
	/*
	 * scroll with insert and delete line where the terminal can, for
	 * less output
	 */
	idlok(stdscr, TRUE);
#ifdef NCURSES_VERSION
	/*
	 * How long Esc waits for the rest of a key such as an arrow, which a
	 * slow link may split. ESCDELAY in the environment wins, as in any
	 * ncurses program.
	 */
	if (!getenv("ESCDELAY")) {
		long ms = repo_config_int(r, "carve.escDelay", 100);

		set_escdelay(ms < 0 ? 0 : ms > 1000 ? 1000 : (int)ms);
	}
#endif
	ui.bg.fd = -1;
	ui.series_hidden = !repo_config_bool(r, "carve.seriesPane", true);
	ui.lay.msg_on = repo_config_bool(r, "carve.messagePane", true);
	ui.all_files = repo_config_bool(r, "carve.allFiles", true);
	{
		struct strbuf warn = STRBUF_INIT;

		load_keys(r, &ui.keys, &warn);
		if (warn.len)
			set_warn("key bindings: %s(see git carve keys)",
				 warn.buf);
		sb_release(&warn);
	}
	init_colors();
	ui.active = P_FILES;
	reload();
	repo_prefetch_drop(r);
	ui.active = start_pane();
	offer_cleanup();
	for (;;) {
		draw();
		c = next_key();
		if (c == ERR)
			continue;
		/*
		 * while a box is shown, the key scrolls or closes it and
		 * does nothing else
		 */
		if (ui.msg.box && c != KEY_RESIZE) {
			if (!msg_box_key(c))
				msg_clear();
			continue;
		}
		msg_clear();
		/* while too small, only quitting and resizing make sense */
		if (too_small() && key_action(&ui.keys, c) != ACT_QUIT)
			continue;
		if (!handle_key(c))
			break;
		ui.cur_act = ACT_NONE;
	}
	endwin();
	cleanup();
	return 0;
}
