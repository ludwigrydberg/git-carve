#!/bin/sh
# SPDX-License-Identifier: MIT
# Key bindings from carve.keys.<action>: a remapped key acts, the replaced
# default no longer does, help shows the user's keys, and a bad config is
# reported in the status line without breaking the defaults.
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

printf 'a\nb\nc\n' >f.c
commit_all base
printf 'a\nB\nc\n' >f.c

git config carve.keys.stage y
git config carve.keys.next-pane "Tab F2"
git config carve.keys.quit Ctrl-Q
tui_start
wait_screen "M f.c"
keys F2
wait_active "Series"
tui_focus "Unstaged: f.c"
# the bar of the diff, with stage as bound
wait_screen "y: stage line  gm: pair"
step_keys : n2 Enter Space
assert_index_text f.c 'a\nb\nc\n'
keys y
wait_index f.c 'a\nb\nB\nc\n'
keys '?'
wait_screen "Keys in the diff"
# next-pane is under "Panes and the view", pages down
_n=5
until screen | grep -q -F "Tab, F2"; do
	_n=$((_n - 1))
	[ "$_n" -gt 0 ] || { screen >&2; fail "next-pane: no Tab, F2"; }
	step_keys PgDn
done
keys Escape
wait_gone "Keys in the diff"
# q is free now, and nothing happens
step_keys q
tmux -L "$TMUX_SOCK" has-session -t t 2>/dev/null || fail "q still quits"
keys C-q
_n=$WAIT_TRIES
while tmux -L "$TMUX_SOCK" has-session -t t 2>/dev/null; do
	_n=$((_n - 1))
	[ "$_n" -gt 0 ] || { screen >&2; fail "Ctrl-Q did not quit"; }
	sleep 0.1
done
check_sanitizers

# a broken config is warned about, and the defaults stay
git config --unset carve.keys.quit
git config carve.keys.nosuch y
tui_start
wait_screen "unknown action 'nosuch'"
close_box
tui_focus "Unstaged: f.c"
tui_quit
