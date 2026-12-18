// SPDX-License-Identifier: MIT
/* Terminal handling, prompts and the list overlay. */
#include "ui/base/term.h"
#include <fcntl.h>
#include <poll.h>
#include "ops/ask.h"
#include "ops/undo.h"
#include "ui/base/text.h"
#include "ui/base/guard.h"
#include "ui/base/msg.h"
#include "ui/base/input.h"

bool ask_yes(struct strbuf *q)
{
	size_t n = strlen(ASK_UNDOES);
	bool yes;

	/* the key in its end only (ask.h), never in a path or a subject */
	if (q->len >= n && !strcmp(q->buf + q->len - n, ASK_UNDOES)) {
		q->len -= n;
		q->buf[q->len] = '\0';
		keys_subst(&ui.keys, ASK_UNDOES, q, false);
	}
	sb_adds(q, " [y/N] ");
	yes = guard_yes(confirm(q->buf));
	sb_release(q);
	return yes;
}

/* In place of a question that does not fit. */
#define QUESTION_NARROW_MSG "a question, too narrow: make it wider or Esc"

/* The lines of fit (n of them) at the bottom of the screen, bold. */
static void draw_question(const struct strbuf *fit, int n)
{
	const char *s = fit->buf, *nl;
	int y = LINES - n;

	attron(A_BOLD);
	for (; y < LINES; y++) {
		nl = strchr(s, '\n');
		move(y, 0);
		clrtoeol();
		put_text(y, 0, COLS, s, nl ? (size_t)(nl - s) : strlen(s));
		s = nl ? nl + 1 : s + strlen(s);
	}
	attroff(A_BOLD);
}

/*
 * The question at the bottom of the screen, and the key that answers it,
 * over the screen drawn again so that no list it follows stays in view.
 * A resize draws the screen and the question again and waits on. While
 * the terminal is too narrow for the question, its words whole and its
 * answer keys, only Esc, a no, answers. The question is shown as it is.
 */
static int ask_key(const char *question)
{
	struct strbuf fit = STRBUF_INIT;
	bool shown;
	int c, n;

	if (ui.redraw)
		ui.redraw();
	for (;;) {
		n = fit_question(question, COLS, QUESTION_LINES, &fit);
		shown = n > 0 && n < LINES;
		/* the message over the lines it needs, else cut */
		if (!shown) {
			n = fit_question(QUESTION_NARROW_MSG, COLS, LINES,
					 &fit);
			if (!n) {
				sb_reset(&fit);
				sb_adds(&fit, QUESTION_NARROW_MSG);
				n = 1;
			}
		}
		draw_question(&fit, n);
		refresh();
		c = user_key();
		if (c == KEY_RESIZE) {
			if (ui.redraw)
				ui.redraw();
			continue;
		}
		if (shown || c == 27)
			break;
	}
	sb_release(&fit);
	msg_clear();
	return c;
}

bool confirm(const char *question)
{
	int c = ask_key(question);

	return c == 'y' || c == 'Y';
}

int confirm_or_cancel(const char *question)
{
	int c = ask_key(question);

	if (c == 'y' || c == 'Y')
		return 1;
	return c == 'n' || c == 'N' || c == '\n' || c == '\r' ||
			       c == KEY_ENTER ?
		       0 :
		       -1;
}

/* Show the first pending warning (e.g. "already pushed"). */
void show_warnings(void)
{
	struct strbuf *w = &ui.r->warn;
	struct strbuf t = STRBUF_INIT;

	if (!w->len)
		return;
	keys_subst(&ui.keys, w->buf, &t, false);
	set_warn("%s", t.buf);
	sb_release(&t);
	sb_reset(w);
}

/* Adopt the real terminal size if it differs from what curses thinks. */
static void sync_size(void)
{
	struct winsize ws;

	if (!ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) && ws.ws_row && ws.ws_col &&
	    (ws.ws_row != LINES || ws.ws_col != COLS))
		resizeterm(ws.ws_row, ws.ws_col);
}

/*
 * Ctrl-Z is handled here rather than by ncurses. Its handler restarts the
 * blocked read, and after fg we could not check the terminal size again,
 * since a stopped process gets no SIGWINCH. Ours only sets a flag and,
 * without SA_RESTART, makes getch() return. next_key() then suspends
 * properly.
 */
volatile sig_atomic_t want_stop;
/*
 * A byte for every Ctrl-Z, so that wait_key wakes up even when the signal
 * came just before it waited (the self-pipe trick)
 */
static int stop_pipe[2] = { -1, -1 };

static void on_sigtstp(int sig)
{
	int e = errno;

	(void)sig;
	want_stop = 1;
	/*
	 * The terminal stopped the gits we run too, which are in our process
	 * group, unless they still block SIGTSTP as spawn.c starts them. They
	 * go on, since we may be waiting for one, and we stop once nothing is
	 * waited for. SIGCONT also drops the SIGTSTP a blocking one holds.
	 */
	kill(0, SIGCONT);
	if (stop_pipe[1] >= 0) {
		ssize_t n = write(stop_pipe[1], "z", 1);

		(void)n;
	}
	errno = e;
}

void set_tstp(bool ours)
{
	struct sigaction sa;
	int i;

	if (ours && stop_pipe[0] < 0 && !pipe(stop_pipe))
		for (i = 0; i < 2; i++) {
			fcntl(stop_pipe[i], F_SETFL,
			      fcntl(stop_pipe[i], F_GETFL) | O_NONBLOCK);
			fcntl(stop_pipe[i], F_SETFD, FD_CLOEXEC);
		}
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = ours ? on_sigtstp : SIG_DFL;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGTSTP, &sa, NULL);
}

void wait_key(int ms)
{
	struct pollfd p[2] = { { .fd = STDIN_FILENO, .events = POLLIN },
			       { .fd = stop_pipe[0], .events = POLLIN } };
	char buf[64];

	if (poll(p, stop_pipe[0] >= 0 ? 2 : 1, ms) > 0 && p[1].revents)
		while (read(stop_pipe[0], buf, sizeof(buf)) > 0)
			;
}

/* Leave curses for a child that needs the terminal. */
void suspend_curses(void)
{
	/* the shell or the child may look at the undo history */
	if (ui.before_child && ui.before_child())
		repo_warn(ui.r, UNDO_FAILED_MSG, sb_str(&ui.r->err));
	set_tstp(false); /* Ctrl-Z in the child stops us all */
	def_prog_mode();
	endwin();
}

void resume_curses(void)
{
	reset_prog_mode();
	set_tstp(true);
	/* the terminal may have been resized while the child had it */
	sync_size();
	keypad(stdscr, TRUE);
	curs_set(0);
	clearok(stdscr, TRUE);
	refresh();
}
