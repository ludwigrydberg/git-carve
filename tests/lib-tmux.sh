# shellcheck shell=sh
# SPDX-License-Identifier: MIT
# Drive the TUI inside a private tmux server.
. "$(dirname "$0")/../lib.sh"
command -v tmux >/dev/null 2>&1 || skip "tmux not installed"

# tmux_sock: a socket of its own for the next tmux server, the one before
# stopped. A server exits when its last session ends, and a client that
# meets it then fails with "server exited unexpectedly".
tmux_sock() {
	if [ -n "${TMUX_SOCK:-}" ]; then
		tmux -L "$TMUX_SOCK" kill-server 2>/dev/null
	fi
	tmux_n=$((${tmux_n:-0} + 1))
	TMUX_SOCK="carve-test-$$-$tmux_n"
	unset TMUX
}

# tui_start runs git carve in a 120x40 detached session in the cwd.
tui_start() {
	tmux_sock
	: >"$tmp/idle"
	tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x "${TUI_W:-120}" -y "${TUI_H:-40}" \
		-s t "LC_ALL=${TUI_LOCALE:-C} TERM=${TUI_TERM:-screen} \
		GIT_CARVE_IDLE=$tmp/idle \
		GIT_CARVE_TEST_FLAGS=check-undo${GIT_CARVE_TEST_FLAGS:+,$GIT_CARVE_TEST_FLAGS} \
		${TUI_ENV} \
		$CARVE 2>>$tmp/tui.err" ||
		fail "tmux new-session"
	trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
	# the first screen can be slow on a cold machine
	wait_screen "Files" 150
}

screen() {
	tmux -L "$TMUX_SOCK" capture-pane -p -t t
}

# inner: the screen without its first column, the left line of the frames
# when the panes are stacked or zoomed, or of the lists side by side. GNU
# cut -c counts bytes, so the UTF-8 lines are taken off whole.
inner() {
	screen | sed -e 's/^┃//;t' -e 's/^│//;t' -e 's/^.//'
}

# wait_inner <regex> is wait_match on inner.
wait_inner() {
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ]; do
		inner | grep -q -- "$1" && return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	return 1
}

# row_sgr <text>: the screen rows with text, with their colour codes
row_sgr() {
	tmux -L "$TMUX_SOCK" capture-pane -e -p -t t | grep -F -- "$1"
}

keys() {
	tmux -L "$TMUX_SOCK" send-keys -t t "$@"
}

# How long the waits below try by default, in tenths of a second. It is
# long, since the suites run in parallel and a busy machine is slow. A wait
# that succeeds returns at once.
WAIT_TRIES=${WAIT_TRIES:-200}

# wait_screen <fixed text> [tries]: wait until the screen shows text.
wait_screen() {
	_n=${2:-$WAIT_TRIES}
	while [ "$_n" -gt 0 ]; do
		screen 2>/dev/null | grep -F -q -- "$1" && return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	echo "--- screen:" >&2
	screen >&2
	check_sanitizers
	fail "timed out waiting for '$1'"
}

# wait_cursor <regex> [pane]: wait until the cursor row of a diff pane
# (cursor_row) matches.
wait_cursor() {
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ]; do
		cursor_row "${2:-1}" | grep -q -- "$1" && return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	return 1
}

# wait_match <regex> waits until a line of the screen matches, and is false
# if it never does.
wait_match() {
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ]; do
		screen | grep -q -- "$1" && return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	return 1
}

# wait_gone <fixed text>: wait until text disappears from the screen.
wait_gone() {
	_n=${2:-$WAIT_TRIES}
	while [ "$_n" -gt 0 ]; do
		screen 2>/dev/null | grep -F -q -- "$1" || return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	screen >&2
	fail "timed out waiting for '$1' to disappear"
}

# wait_index <path> <expected text>: poll until the index holds text.
wait_index() {
	printf '%b' "$2" >"$tmp/want"
	_want=$(file_hash "$tmp/want")
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ]; do
		[ "$(index_blob "$1")" = "$_want" ] && return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	screen >&2
	assert_index "$1" "$tmp/want"
}

# close_box closes the box a refusal or a warning shows mid-screen, whose
# footer ends in "key: close". The key does nothing else.
close_box() {
	wait_screen "key: close"
	keys Escape
	wait_gone "key: close"
}

# tui_quit sends q, after closing a box still shown
tui_quit() {
	if screen 2>/dev/null | grep -F -q -- "key: close"; then
		keys Escape
		wait_gone "key: close"
	fi
	keys q
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ]; do
		if ! tmux -L "$TMUX_SOCK" has-session -t t 2>/dev/null; then
			check_sanitizers
			return 0
		fi
		sleep 0.1
		_n=$((_n - 1))
	done
	screen >&2
	fail "TUI did not exit"
}

# Diff pane rows, inside the frames right of the Files pane, that carry
# the cursor marker. $1 is 1 for the Unstaged pane and 2 for the Staged
# pane.
cursor_row() {
	screen | cut -c33- | grep '^>' | sed -n "${1:-1}p" | sed 's/.$//; s/ *$//'
}

# tui_start runs the TUI with GIT_CARVE_IDLE=$tmp/idle. It writes "idle" to
# that file when nothing is left to do but wait for a key, and "busy" when a key
# comes. The waits below use it to measure a step on any machine: every
# git that the step's keys cause runs before the TUI is idle again, and
# none of an earlier step's runs after.
# how often the TUI was idle so far
idle_count() {
	awk '$0 == "idle" { n++ } END { print n + 0 }' "$tmp/idle" 2>/dev/null ||
		echo 0
}

# wait_idle: until the TUI waits for a key with nothing pending
wait_idle() {
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ]; do
		[ "$(tail -n 1 "$tmp/idle" 2>/dev/null)" = idle ] && return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	screen >&2
	fail "the TUI never became idle (last: $(tail -n 1 "$tmp/idle"))"
}

# idle_after <count>: until the TUI is idle again after that count, once
# the keys sent since have been handled
idle_after() {
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ]; do
		[ "$(idle_count)" -gt "$1" ] &&
			[ "$(tail -n 1 "$tmp/idle" 2>/dev/null)" = idle ] && return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	screen >&2
	fail "the TUI did not become idle after the keys ($(idle_count) times idle, last: $(tail -n 1 "$tmp/idle"))"
}

# step_keys <keys...>: once idle, send the keys in one write and wait
# until they are handled and the TUI is idle again
step_keys() {
	wait_idle
	_ic=$(idle_count)
	keys "$@"
	idle_after "$_ic"
}

# fcur prints the Files pane's cursor row (inside its frame, the columns 2
# to 30).
fcur() {
	screen | cut -c2-30 | grep '^>'
}

# wait_fcur <regex> waits until the Files pane's cursor row (inside its
# frame, the columns 2 to 30) matches, and fails the test if it never does.
wait_fcur() {
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ]; do
		screen | cut -c2-30 | grep '^>' | grep -q -- "$1" && return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	screen >&2
	fail "Files cursor not on '$1'"
}

# The TUI's stderr goes to $tmp/tui.err, where sanitizer reports end up,
# and those of check-undo: a key that changed the repository without an
# undo entry (act_table.c).
check_sanitizers() {
	if grep -q -e 'runtime error' -e 'Sanitizer' -e '^check-undo:' \
		"$tmp/tui.err" 2>/dev/null
	then
		cat "$tmp/tui.err" >&2
		fail "sanitizer or check-undo report from the TUI"
	fi
}

# Whether the screen uses colours (SGR 30-37, 40-47, 90-107, 38;5 or 48;5).
screen_has_colors() {
	tmux -L "$TMUX_SOCK" capture-pane -e -p -t t |
		grep -E -q "$(printf '\033')\[([0-9]+;)*(3[0-7]|4[0-7]|9[0-7]|10[0-7]|38;5|48;5)(;|m)"
}

tui_resize() {
	tmux -L "$TMUX_SOCK" resize-window -t t -x "$1" -y "$2" ||
		fail "tmux resize-window $1x$2"
}

# The row (1-based) of the screen that contains text, or empty.
screen_row() {
	screen | grep -n -F -- "$1" | head -n 1 | cut -d: -f1
}

# active_title: the title of the active pane, as the top line of its frame
# shows it ("Files: 1/3"). It is the one title in bold on a background.
# A bar inside a pane (the file's bar with all files shown) starts after
# the side line of the frame and is none.
active_title() {
	tmux -L "$TMUX_SOCK" capture-pane -e -p -t t | awk '
	{
		line = $0; bold = 0; bg = 0; title = ""; n = length(line)
		prev = ""; skip = 0
		for (i = 1; i <= n; i++) {
			c = substr(line, i, 1)
			if (c == "\033") {
				j = index(substr(line, i), "m")
				split(substr(line, i + 2, j - 3), p, ";")
				for (k = 1; k in p; k++) {
					v = p[k] + 0
					if (v == 0) { bold = 0; bg = 0 }
					else if (v == 1) bold = 1
					else if (v == 22) bold = 0
					else if (v == 7 || (v >= 40 && v <= 47) ||
						 v == 48) bg = 1
					else if (v == 27 || v == 49) bg = 0
					if (v == 38 || v == 48) k += 2
				}
				delete p
				i += j - 1
				continue
			}
			if (c == "\016" || c == "\017")
				continue
			if (bold && bg && title == "" && !skip &&
			    index("x|#\202\203│┃", prev) && prev != "")
				skip = 1
			if (bold && bg && !skip)
				title = title c
			else if (title != "")
				break
			else if (!(bold && bg))
				skip = 0
			prev = c
		}
		sub(/^ +/, "", title)
		sub(/ +$/, "", title)
		if (title != "") {
			print title
			exit
		}
	}'
}

# wait_active <fixed text>: wait until the active pane's title has text
wait_active() {
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ]; do
		active_title | grep -F -q -- "$1" && return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	screen >&2
	fail "active pane not '$1' (it is '$(active_title)')"
}

# tui_focus <title>: Tab until the active pane's title has title, so
# that a test does not depend on the order Tab goes in (start-view.sh
# checks that)
tui_focus() {
	_t=0
	while ! active_title | grep -F -q -- "$1"; do
		[ "$_t" -lt 8 ] || {
			screen >&2
			fail "Tab does not reach '$1' (at '$(active_title)')"
		}
		step_keys Tab
		_t=$((_t + 1))
	done
}

# vim_focus <pane>: the cursor into a pane of the Vim plugin's view
# (files, diff, series, message)
vim_focus() {
	keys ":call carve#view#Focus(\"$1\")" Enter
}

# vim_resize <columns> [rows]: resize the window once Vim waits for a key.
# Vim drops a resize that comes while it draws the screen, and keeps the
# old size until the next one. Its echo shows that the keys before were
# done. The text typed is not the one shown.
vim_idle=0
vim_resize() {
	vim_idle=$((vim_idle + 1))
	keys ":echo 'carve-idle-' .. $vim_idle" Enter
	wait_screen "carve-idle-$vim_idle"
	tmux -L "$TMUX_SOCK" resize-window -t t -x "$1" ${2:+-y "$2"} ||
		fail "tmux resize-window $1x$2"
}

# dialog_text: the lines of the open question dialog inside its frame,
# without its answer keys, as one line (ASCII lines)
dialog_text() {
	screen | awk '{ l[NR] = $0 }
		!f && (c = index($0, "x y Confirm") + index($0, "x y yes")) { f = NR }
		END {
			if (!f)
				exit
			r = index(substr(l[f + 1], c), "j") + c - 1
			for (t = f - 1; t > 1 && substr(l[t], c, 1) == "x"; t--)
				;
			for (i = t + 1; i < f; i++)
				printf "%s ", substr(l[i], c + 2, r - c - 2)
		}' | tr -s ' ' ' ' | sed 's/^ //; s/ $//'
}

# answer_rewrite: the question before a rewrite of commits below HEAD
# (ask_rewrite_text), in the TUI or Vim, answered yes.
answer_rewrite() {
	wait_screen 'new id'
	keys y
}
