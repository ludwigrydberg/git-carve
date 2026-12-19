// SPDX-License-Identifier: MIT
/*
 * Key names, default bindings and user bindings from git config: the table
 * of every action with its name and keys (its help is in ops/help.c), and
 * reading the bindings and applying them.
 */
#include "ui/base/keys.h"
#include "ui/ui_int.h"
#include "ui/draw/layout.h"
#include "ui/actions/nav.h"

#include <curses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const struct action_info actions[NACTIONS] = {
	[ACT_NONE] = { "", "" },
	[ACT_QUIT] = { "quit", "q" },
	[ACT_HELP] = { "help", "?" },
	[ACT_NEXT_PANE] = { "next-pane", "Tab" },
	[ACT_PREV_PANE] = { "prev-pane", "Shift-Tab" },
	[ACT_DOWN] = { "down", "j Down" },
	[ACT_UP] = { "up", "k Up" },
	[ACT_PAGE_DOWN] = { "page-down", "PgDn Ctrl-F" },
	[ACT_PAGE_UP] = { "page-up", "PgUp Ctrl-B" },
	[ACT_TOP] = { "top", "gg Home" },
	[ACT_BOTTOM] = { "bottom", "G End" },
	[ACT_SCROLL_LEFT] = { "scroll-left", "h Left" },
	[ACT_SCROLL_RIGHT] = { "scroll-right", "l Right" },
	[ACT_HALF_DOWN] = { "half-page-down", "Ctrl-D" },
	[ACT_HALF_UP] = { "half-page-up", "Ctrl-U" },
	[ACT_LINE_DOWN] = { "scroll-down", "Ctrl-E" },
	[ACT_LINE_UP] = { "scroll-up", "Ctrl-Y" },
	[ACT_SCROLL_CENTER] = { "scroll-center", "zz" },
	[ACT_SCROLL_TOP] = { "scroll-cursor-top", "zt" },
	[ACT_SCROLL_BOTTOM] = { "scroll-cursor-bottom", "zb" },
	[ACT_SCREEN_TOP] = { "screen-top", "H" },
	[ACT_SCREEN_MIDDLE] = { "screen-middle", "M" },
	[ACT_SCREEN_BOTTOM] = { "screen-bottom", "L" },
	[ACT_LINE_START] = { "line-start", "0" },
	[ACT_LINE_END] = { "line-end", "$" },
	[ACT_NEXT_HUNK] = { "next-hunk", "]" },
	[ACT_PREV_HUNK] = { "prev-hunk", "[" },
	[ACT_NEXT_CHANGE] = { "next-change", ")" },
	[ACT_PREV_CHANGE] = { "prev-change", "(" },
	[ACT_NEXT_FILE] = { "next-file", "}" },
	[ACT_PREV_FILE] = { "prev-file", "{" },
	[ACT_MORE_CONTEXT] = { "more-context", "+ =" },
	[ACT_LESS_CONTEXT] = { "less-context", "-" },
	[ACT_FUNC_CONTEXT] = { "function-context", "W" },
	[ACT_SHOW_WS] = { "show-whitespace", "gl" },
	[ACT_IGNORE_WS] = { "ignore-whitespace", "w" },
	[ACT_GOTO] = { "goto-line", ":" },
	[ACT_SEARCH] = { "search", "/" },
	[ACT_SEARCH_NEXT] = { "search-next", "n" },
	[ACT_SEARCH_PREV] = { "search-prev", "N" },
	[ACT_SEARCH_LIST] = { "search-list", "g/" },
	[ACT_STAGE] = { "stage", "Space" },
	[ACT_STAGE_FILE] = { "stage-file", "Enter" },
	[ACT_RANGE] = { "range", "v" },
	[ACT_MARK] = { "mark", "m" },
	[ACT_SELECT_HUNK] = { "select-hunk", "a" },
	[ACT_CLEAR] = { "clear", "Esc" },
	[ACT_EDIT] = { "edit", "e" },
	[ACT_OPEN_WHOLE] = { "open-file", "E" },
	[ACT_DISCARD] = { "discard", "d" },
	[ACT_OURS] = { "take-ours", "O" },
	[ACT_THEIRS] = { "take-theirs", "T" },
	[ACT_COMMIT] = { "commit", "c" },
	[ACT_AMEND] = { "amend", "A" },
	[ACT_SIGNOFF] = { "signoff", "Ctrl-S" },
	[ACT_SPLIT] = { "split", "s" },
	[ACT_FIXUP] = { "fixup-to", "t" },
	[ACT_ABSORB] = { "absorb", "ga" },
	[ACT_NEXT_COMMIT] = { "next-commit", "J" },
	[ACT_PREV_COMMIT] = { "prev-commit", "K" },
	[ACT_SHOW_COMMIT] = { "show-commit", "D" },
	[ACT_FINISH] = { "finish", "ZZ" },
	[ACT_REMOVE] = { "remove", "R" },
	[ACT_MARK_PAIR] = { "mark-pair", "gm" },
	[ACT_ABORT] = { "abort", "X" },
	[ACT_UNDO] = { "undo", "u" },
	[ACT_REFRESH] = { "refresh", "F5" },
	[ACT_REWORD] = { "reword", "r" },
	[ACT_ZOOM] = { "zoom", "o" },
	[ACT_RESIZE] = { "resize", "Ctrl-W" },
	[ACT_ALL_FILES] = { "all-files", "gD" },
	[ACT_PANE_SERIES] = { "focus-series", "1" },
	[ACT_PANE_MESSAGE] = { "focus-message", "2" },
	[ACT_PANE_DIFF] = { "focus-diff", "3" },
	[ACT_PANE_FILES] = { "focus-files", "4" },
	[ACT_LAST_PANE] = { "last-pane", "`" },
	[ACT_SERIES_PANE] = { "series-pane", "gS" },
	[ACT_MESSAGE_PANE] = { "message-pane", "gc" },
	[ACT_REPAINT] = { "repaint", "Ctrl-L" },
	[ACT_LOAD_DIFF] = { "load-diff", "gd" },
	[ACT_IGNORE] = { "ignore", "gi" },
	[ACT_FIXUP_COMMIT] = { "fixup", "f" },
	[ACT_AMEND_COMMIT] = { "amend-fixup", "F" },
	[ACT_SQUASH] = { "squash", "S" },
	[ACT_SIGNOFF_SERIES] = { "signoff-series", "gt" },
	[ACT_TRAILERS] = { "trailers", "gT" },
	[ACT_SQUASH_INTO] = { "squash-into", "gs" },
	[ACT_DROP_COMMIT] = { "drop-commit", "gR" },
	[ACT_MOVE_COMMIT] = { "move-commit", "gp" },
	[ACT_PREFIX] = { "", "" },
};

static const struct {
	const char *name;
	int code;
} named[] = {
	{ "Space", ' ' },
	{ "Tab", '\t' },
	{ "Shift-Tab", KEY_BTAB },
	{ "BTab", KEY_BTAB },
	{ "Esc", 27 },
	{ "Escape", 27 },
	{ "Up", KEY_UP },
	{ "Down", KEY_DOWN },
	{ "Left", KEY_LEFT },
	{ "Right", KEY_RIGHT },
	{ "PgUp", KEY_PPAGE },
	{ "PageUp", KEY_PPAGE },
	{ "PgDn", KEY_NPAGE },
	{ "PageDown", KEY_NPAGE },
	{ "Home", KEY_HOME },
	{ "End", KEY_END },
	{ "Ins", KEY_IC },
	{ "Insert", KEY_IC },
	{ "Del", KEY_DC },
	{ "Delete", KEY_DC },
};

int key_parse(const char *s, int codes[4])
{
	size_t i;
	int n;

	if (!s || !*s)
		return 0;
	if (!s[1] && s[0] > ' ' && s[0] < 0x7f) {
		codes[0] = (unsigned char)s[0];
		return 1;
	}
	if (!strcasecmp(s, "Enter") || !strcasecmp(s, "Return")) {
		codes[0] = '\n';
		codes[1] = '\r';
		codes[2] = KEY_ENTER;
		return 3;
	}
	if (!strcasecmp(s, "Backspace")) {
		codes[0] = KEY_BACKSPACE;
		codes[1] = 127;
		codes[2] = 8;
		return 3;
	}
	for (i = 0; i < ARRAY_SIZE(named); i++) {
		if (!strcasecmp(s, named[i].name)) {
			codes[0] = named[i].code;
			return 1;
		}
	}
	if (!strncasecmp(s, "Ctrl-", 5) && s[5] && !s[6]) {
		char c = s[5];

		if (c >= 'a' && c <= 'z')
			c -= 'a' - 'A';
		if (c >= 'A' && c <= 'Z') {
			codes[0] = c - 'A' + 1;
			return 1;
		}
		return 0;
	}
	if ((s[0] == 'F' || s[0] == 'f') && s[1] >= '1' && s[1] <= '9' &&
	    !parse_int(s + 1, NULL, &n) && n >= 1 && n <= 12 &&
	    strlen(s) <= 3) {
		codes[0] = KEY_F(n);
		return 1;
	}
	return 0;
}

const char *key_label(int code)
{
	static char buf[16];
	size_t i;

	if (code == '\n' || code == '\r' || code == KEY_ENTER)
		return "Enter";
	if (code == KEY_BACKSPACE || code == 127 || code == 8)
		return "Backspace";
	for (i = 0; i < ARRAY_SIZE(named); i++)
		if (named[i].code == code)
			return named[i].name;
	if (code > ' ' && code < 0x7f) {
		buf[0] = (char)code;
		buf[1] = '\0';
		return buf;
	}
	if (code >= 1 && code <= 26) {
		snprintf(buf, sizeof(buf), "Ctrl-%c", 'A' + code - 1);
		return buf;
	}
	if (code >= KEY_F(1) && code <= KEY_F(12)) {
		snprintf(buf, sizeof(buf), "F%d", code - KEY_F0);
		return buf;
	}
	snprintf(buf, sizeof(buf), "#%d", code);
	return buf;
}

/* "gg": a sequence of two printable keys (tried when not a key name). */
static bool seq_parse(const char *s, int *first, int *second)
{
	if (strlen(s) != 2 || s[0] <= ' ' || s[0] >= 0x7f || s[1] <= ' ' ||
	    s[1] >= 0x7f)
		return false;
	*first = (unsigned char)s[0];
	*second = (unsigned char)s[1];
	return true;
}

/*
 * Forget the sequences that start with first, which becomes a plain key
 * again.
 */
static void drop_prefix(struct keymap *km, int first)
{
	memset(km->seq[first], 0, sizeof(km->seq[first]));
	km->act[first] = ACT_NONE;
}

/*
 * Bind every key in a space separated list. Returns false on a bad name.
 * locked and slocked are the keys and sequences the user bound up to now,
 * which a later binding may not take, or NULL for the defaults.
 */
static bool bind_list(struct keymap *km, enum action a, const char *list,
		      bool *locked, bool *slocked, struct strbuf *warn)
{
	char *copy = xstrdup(list), *tok, *save = NULL;
	bool ok = true;

	for (tok = strtok_r(copy, " \t", &save); tok;
	     tok = strtok_r(NULL, " \t", &save)) {
		int codes[4], n = key_parse(tok, codes), i, s1, s2;

		if (!n && seq_parse(tok, &s1, &s2)) {
			enum action was = km->seq[s1][s2];

			if (locked &&
			    ((locked[s1] && km->act[s1] != ACT_PREFIX) ||
			     (slocked[s1 * KEYSEQ_SIZE + s2] && was != a))) {
				if (warn)
					sb_addf(warn,
						"carve.keys.%s: '%s' is "
						"already bound to %s\n",
						actions[a].name, tok,
						actions[was ? was : km->act[s1]]
							.name);
				ok = false;
				continue;
			}
			/*
			 * a key of its own until now, which starts
			 * sequences from here on
			 */
			km->act[s1] = ACT_PREFIX;
			km->seq[s1][s2] = (unsigned char)a;
			if (slocked)
				slocked[s1 * KEYSEQ_SIZE + s2] = true;
			continue;
		}
		if (!n) {
			if (warn)
				sb_addf(warn,
					"carve.keys.%s: unknown key '%s'\n",
					actions[a].name, tok);
			ok = false;
			continue;
		}
		for (i = 0; i < n; i++) {
			if (locked && locked[codes[i]] &&
			    km->act[codes[i]] != a) {
				if (warn)
					sb_addf(warn,
						"carve.keys.%s: '%s' is "
						"already bound to %s\n",
						actions[a].name, tok,
						actions[km->act[codes[i]]].name);
				ok = false;
				continue;
			}
			if (codes[i] < KEYSEQ_SIZE && slocked &&
			    km->act[codes[i]] == ACT_PREFIX &&
			    memchr(slocked + (size_t)codes[i] * KEYSEQ_SIZE, 1,
				   KEYSEQ_SIZE)) {
				if (warn)
					sb_addf(warn,
						"carve.keys.%s: '%s' starts "
						"a sequence bound in "
						"carve.keys\n",
						actions[a].name, tok);
				ok = false;
				continue;
			}
			/* a key that started sequences, which end here */
			if (codes[i] < KEYSEQ_SIZE &&
			    km->act[codes[i]] == ACT_PREFIX)
				drop_prefix(km, codes[i]);
			km->act[codes[i]] = (unsigned char)a;
			if (locked)
				locked[codes[i]] = true;
		}
	}
	free(copy);
	return ok;
}

void keymap_defaults(struct keymap *km)
{
	int a;

	memset(km, 0, sizeof(*km));
	for (a = 1; a < NACTIONS; a++)
		bind_list(km, (enum action)a, actions[a].keys, NULL, NULL,
			  NULL);
}

enum action action_by_name(const char *name, size_t len)
{
	int a;

	for (a = 1; a < NACTIONS; a++)
		if (strlen(actions[a].name) == len &&
		    !strncasecmp(actions[a].name, name, len))
			return (enum action)a;
	return ACT_NONE;
}

static void unbind(struct keymap *km, enum action a)
{
	int k, s;

	for (k = 0; k < KEYMAP_SIZE; k++)
		if (km->act[k] == a)
			km->act[k] = ACT_NONE;
	for (k = 0; k < KEYSEQ_SIZE; k++) {
		bool any = false;

		if (km->act[k] != ACT_PREFIX)
			continue;
		for (s = 0; s < KEYSEQ_SIZE; s++) {
			if (km->seq[k][s] == a)
				km->seq[k][s] = ACT_NONE;
			any |= km->seq[k][s] != ACT_NONE;
		}
		/* with no sequence left it is a plain key again */
		if (!any)
			km->act[k] = ACT_NONE;
	}
}

void keymap_apply(struct keymap *km, const char *config, struct strbuf *warn)
{
	static const char prefix[] = "carve.keys.";
	const char *end = config + strlen(config);
	bool slocked[KEYSEQ_SIZE * KEYSEQ_SIZE];
	bool configured[NACTIONS] = { false };
	bool locked[KEYMAP_SIZE] = { false };
	const char *pos = config;
	const char *l;
	size_t len;
	int a;

	memset(slocked, 0, sizeof(slocked));
	while ((l = next_line(&pos, end, &len))) {
		const char *sp = memchr(l, ' ', len);
		struct keymap before = *km;
		enum action act;
		char *value;
		size_t nl;

		nl = sp ? (size_t)(sp - l) : len;

		if (len < sizeof(prefix) - 1 ||
		    strncasecmp(l, prefix, sizeof(prefix) - 1))
			continue;
		act = action_by_name(l + sizeof(prefix) - 1,
				     nl - (sizeof(prefix) - 1));
		if (act == ACT_NONE) {
			sb_addf(warn,
				"unknown action '%.*s' in carve.keys "
				"(see git carve keys)\n",
				(int)(nl - (sizeof(prefix) - 1)),
				l + sizeof(prefix) - 1);
			continue;
		}
		configured[act] = true;
		value = sp ? xstrndup(sp + 1, len - nl - 1) : xstrdup("");
		unbind(km, act);
		if (strcasecmp(value, "none") &&
		    (!*value ||
		     !bind_list(km, act, value, locked, slocked, warn))) {
			if (!*value)
				sb_addf(warn, "carve.keys.%s: no key given\n",
					actions[act].name);
			/* keep the defaults of this action */
			*km = before;
		}
		free(value);
	}
	/* an action that lost all its keys to others is worth a note */
	for (a = 1; a < NACTIONS; a++) {
		bool any = false;
		int k;

		for (k = 0; k < KEYMAP_SIZE && !any; k++)
			any = km->act[k] == a;
		for (k = 0; k < KEYSEQ_SIZE * KEYSEQ_SIZE && !any; k++)
			any = km->seq[k / KEYSEQ_SIZE][k % KEYSEQ_SIZE] == a;
		if (!any && *actions[a].keys && !configured[a])
			sb_addf(warn, "action %s has no key any more\n",
				actions[a].name);
	}
}

void keymap_seq_hint(const struct keymap *km, int first, struct strbuf *out)
{
	int k;

	sb_adds(out, key_label(first));
	sb_adds(out, ":");
	if (first <= 0 || first >= KEYSEQ_SIZE)
		return;
	for (k = 1; k < KEYSEQ_SIZE; k++) {
		enum action a = (enum action)km->seq[first][k];

		if (a != ACT_NONE)
			sb_addf(out, "  %s %s", key_label(k), actions[a].name);
	}
}

void keymap_describe(const struct keymap *km, enum action a, struct strbuf *out)
{
	bool seen_enter = false, seen_bs = false;
	size_t start = out->len;
	int k;

	/* defaults first, in their documented order, then the rest */
	for (k = 0; k < KEYMAP_SIZE; k++) {
		const char *n;

		if (km->act[k] != a)
			continue;
		n = key_label(k);
		if (!strcmp(n, "Enter")) {
			if (seen_enter)
				continue;
			seen_enter = true;
		}
		if (!strcmp(n, "Backspace")) {
			if (seen_bs)
				continue;
			seen_bs = true;
		}
		if (out->len > start)
			sb_adds(out, ", ");
		sb_adds(out, n);
	}
	for (k = 0; k < KEYSEQ_SIZE * KEYSEQ_SIZE; k++) {
		if (km->seq[k / KEYSEQ_SIZE][k % KEYSEQ_SIZE] != a)
			continue;
		if (out->len > start)
			sb_adds(out, ", ");
		sb_addf(out, "%c%c", k / KEYSEQ_SIZE, k % KEYSEQ_SIZE);
	}
	if (out->len == start)
		sb_adds(out, "(none)");
}

int keymap_first(const struct keymap *km, enum action a)
{
	int k;

	for (k = 0; k < KEYMAP_SIZE; k++)
		if (km->act[k] == a)
			return k;
	return -1;
}

const char *keymap_key(const struct keymap *km, enum action a, char *buf,
		       size_t size)
{
	int k = keymap_first(km, a), x, y;

	if (k >= 0) {
		snprintf(buf, size, "%s", key_label(k));
		return buf;
	}
	/* a sequence such as gg, zz or gc */
	for (x = 1; x < KEYSEQ_SIZE; x++) {
		for (y = 1; y < KEYSEQ_SIZE; y++) {
			char first[16];

			if (km->seq[x][y] != a)
				continue;
			snprintf(first, sizeof(first), "%s", key_label(x));
			snprintf(buf, size, "%s%s", first, key_label(y));
			return buf;
		}
	}
	return NULL;
}

/* {keep} is no action of its own: the finish, then y at its question. */
static const char *keep_as_finish(const char *in, struct strbuf *pre)
{
	const char *k;

	while ((k = strstr(in, "{keep}"))) {
		sb_add(pre, in, k - in);
		sb_adds(pre, "{finish} then y");
		in = k + strlen("{keep}");
	}
	sb_adds(pre, in);
	return pre->buf;
}

void keys_subst(const struct keymap *km, const char *in, struct strbuf *out,
		bool fmt)
{
	struct strbuf pre = STRBUF_INIT;
	const char *p = keep_as_finish(in, &pre);

	while (*p) {
		const char *close = *p == '{' ? strchr(p, '}') : NULL;
		size_t a, n = close ? (size_t)(close - p - 1) : 0;

		for (a = 1; close && a < NACTIONS; a++)
			if (strlen(actions[a].name) == n && n &&
			    !strncmp(p + 1, actions[a].name, n))
				break;
		if (!close || a == NACTIONS) {
			sb_add(out, p, 1);
			p++;
			continue;
		}
		{
			struct strbuf lab = STRBUF_INIT;
			char buf[32];
			const char *k = keymap_key(km, (enum action)a, buf,
						   sizeof(buf));
			size_t i;

			/*
			 * an unbound action shows its name, which tells
			 * how to bind it
			 */
			if (k)
				sb_adds(&lab, k);
			else
				sb_addf(&lab, "<%s>", actions[a].name);
			for (i = 0; i < lab.len; i++) {
				if (fmt && lab.buf[i] == '%')
					sb_addch(out, '%');
				sb_addch(out, lab.buf[i]);
			}
			sb_release(&lab);
		}
		p = close + 1;
	}
	sb_release(&pre);
}
