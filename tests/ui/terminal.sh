#!/bin/sh
# SPDX-License-Identifier: MIT
# Terminal handling, a small 80x24 terminal, resizing down to "too small"
# and back, a resize while the editor runs, and Ctrl-Z and fg.
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

printf 'one\ntwo\nthree\n' >f.c
printf 'x\n' >g.c
commit_all base
printf 'one\nTWO\nthree\nfour\n' >f.c
printf 'y\n' >g.c

# --- 80x24, everything fits and works
TUI_W=80 TUI_H=24 tui_start
wait_screen "M f.c"
wait_screen "Unstaged: f.c"
wait_screen "Staged: f.c"
[ "$(screen_row 'Tab: pane')" = 23 ] || fail "status line at 80x24"
tui_focus "Unstaged:"
keys : 2 Enter Space
wait_index f.c 'one\ntwo\nTWO\nthree\n'
keys '?'
wait_screen "Keys in the diff"
wait_screen "(1-"
keys G
wait_match '(\([0-9]*\)-\([0-9]*\) of \2)' || fail "G: $(screen | tail -n 3)"
keys g g
wait_screen "(1-"
keys '?'
wait_screen "All keys"
keys q
wait_gone "All keys"
# a list to pick from at 80x24, f in the Staged pane
tui_focus "Staged:"
keys t
wait_screen "Move what is staged into which commit?"
wait_screen "Esc: cancel"
keys Escape
wait_gone "Move what is staged into which commit?"
tui_focus "Unstaged:"

# wait_row <text> <row>: until text is on that row (after a resize the
# old screen, with the text on its old row, can still be there)
wait_row() {
	_n=$WAIT_TRIES
	while [ "$(screen_row "$1")" != "$2" ]; do
		_n=$((_n - 1))
		[ "$_n" -gt 0 ] ||
			fail "'$1' on row $(screen_row "$1"), not $2: $(screen)"
		sleep 0.1
	done
}

# --- resize bigger, too small (keys ignored), and back
tui_resize 120 40
wait_row 'Tab: pane' 39
tui_resize 30 8
wait_screen "terminal too small"
wait_screen "need 40x10, have 30x8"
before=$(index_blob f.c)
step_keys Space j Space c
[ "$(index_blob f.c)" = "$before" ] || fail "keys acted while too small"
tui_resize 100 30
wait_gone "terminal too small"
wait_row 'Tab: pane' 29
keys : 4 Enter Space
wait_index f.c 'one\ntwo\nTWO\nthree\nfour\n'
tui_quit

# --- a resize while the editor has the terminal, written once the socket
# of the session is known
export GIT_EDITOR="$tmp/editor"
tui_start
cat >"$tmp/editor" <<X
#!/bin/sh
tmux -L "$TMUX_SOCK" resize-window -t t -x 90 -y 26
sleep 0.3
exit 0
X
chmod +x "$tmp/editor"
wait_screen "M f.c"
keys e
# the status line on the last row of the new size once the editor is done.
# Wait for it, since the editor may take a while on a busy machine.
_n=$WAIT_TRIES
while [ "$(screen_row 'Tab: pane')" != 25 ] && [ "$_n" -gt 0 ]; do
	sleep 0.1
	_n=$((_n - 1))
done
[ "$(screen_row 'Tab: pane')" = 25 ] ||
	fail "size change during the editor not picked up: $(screen_row 'Tab: pane')"
tui_quit
export GIT_EDITOR=true

# --- Ctrl-Z and fg from an interactive shell
tmux_sock
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 100 -y 30 -s t \
	"PS1='SHELL> ' LC_ALL=C TERM=screen sh -i" ||
	fail "tmux shell"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "SHELL>"
fg_command() {
	tmux -L "$TMUX_SOCK" display -p -t t '#{pane_current_command}'
}
shell_command=$(fg_command)
# wait_shell: until the shell has the terminal again, git carve stopped or
# gone. Prompts of earlier runs on the screen say nothing about that, and
# keys sent before it would go to git carve.
wait_shell() {
	_n=$WAIT_TRIES
	while [ "$(fg_command)" != "$shell_command" ]; do
		_n=$((_n - 1))
		[ "$_n" -gt 0 ] || fail "git carve did not stop: $(screen)"
		sleep 0.1
	done
}
keys "cd '$PWD' && '$CARVE' 2>>'$tmp/tui.err'" Enter
wait_screen "M f.c"
keys C-z
wait_shell
# resize while stopped, then come back
tui_resize 90 28
keys fg Enter
wait_row 'Tab: pane' 27
keys g g Enter
wait_screen "Staged (1)"
keys q
wait_shell

# Ctrl-Z while a git runs (a slow diff of an untracked file) stops git
# carve once that git is done, with no key after it
echo N >n.t
git_shim 'case "$*" in *--no-index*n.t*) sleep 2 ;; esac'
keys "'$CARVE' 2>>'$tmp/tui.err'" Enter
wait_screen "M f.c"
keys / n.t Enter
wait_screen "loading the diff of n.t"
keys C-z
wait_shell
rm "$tmp/bin/git"
keys fg Enter
wait_screen "Tab: pane"
keys q
wait_shell

# Ctrl-Z while git carve waits for the answer of a cat-file worker, which
# the terminal stops too. The worker goes on, and git carve stops once it
# has its answer. The worker that starts after the others are killed
# waits for go.
git_shim "case \"\$*\" in *'cat-file --batch'*)
	echo \$\$ >>'$tmp/cat.pids'
	if [ -e '$tmp/hold' ]; then
		: >'$tmp/asked'
		while [ ! -e '$tmp/go' ]; do sleep 0.1; done
	fi ;;
esac"
keys "'$CARVE' 2>>'$tmp/tui.err'" Enter
wait_screen "M f.c"
: >"$tmp/hold"
# shellcheck disable=SC2046
kill $(cat "$tmp/cat.pids") 2>/dev/null || :
keys r
_n=$WAIT_TRIES
while [ ! -e "$tmp/asked" ]; do
	_n=$((_n - 1))
	[ "$_n" -gt 0 ] || fail "no cat-file worker asked after r"
	sleep 0.1
done
keys C-z
: >"$tmp/go"
wait_shell
rm "$tmp/bin/git"
keys fg Enter
wait_screen "Tab: pane"
keys q
wait_shell
check_sanitizers
