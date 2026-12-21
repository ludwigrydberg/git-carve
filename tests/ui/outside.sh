#!/bin/sh
# SPDX-License-Identifier: MIT
# A move stopped at a conflict, then a reset of another program. P4
# changes the line the move takes out, so the tree it should make cannot
# be known: ZZ in the TUI and in the Vim plugin stops, ZZ again asks to
# keep it, and y finishes it and says that a commit is gone, with the key
# that takes the move back.
. "$(dirname "$0")/../lib-tmux.sh"
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

i=1
while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
edit "l 20" "l 20 P2"
edit "l 30" "l 30 P2x"
commit_all P2
edit "l 35" "l 35 P3"
commit_all P3
edit "l 30 P2x" "l 30 P4"
commit_all P4
tip=$(git rev-parse HEAD)

# stopped: the move stopped at P4, then the reset
stopped() {
	git checkout -q -f main
	git reset -q --hard "$tip"
	must_fail carve move HEAD~2 a.c o30,n30 --out
	git reset -q --hard
}

stopped
tui_start
wait_screen 'MOVE'
keys Z Z
wait_screen 'cannot tell the tree'
wait_screen 'ZZ then y keeps it'
keys Escape
wait_gone 'cannot tell the tree'
keys Z Z
wait_screen 'keep HEAD as you resolved it'
keys y
wait_screen 'fewer commits'
wait_screen 'u takes the move back'
tui_quit

command -v vim >/dev/null 2>&1 || exit 0
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa || exit 0
plugin=$(cd "$TESTS_DIR/../vim" && pwd)
vim_moving() {
	tmux_sock
	tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 160 -y 40 -s t \
		"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
		--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
		-c 'runtime plugin/carve.vim' -c Carve" ||
		fail "tmux new-session"
	trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
	wait_screen 'MOVE' 150
	vim_focus series
}

stopped
vim_moving
keys Z Z
wait_screen 'ZZ then y keeps it'
keys Z Z
wait_screen 'keep HEAD as you resolved it'
keys y
wait_screen 'fewer commits'
wait_screen 'u takes the move back'

# Finish chosen in the help list says the same after its question
tmux -L "$TMUX_SOCK" kill-server 2>/dev/null
stopped
vim_moving
keys Z Z
wait_screen 'ZZ then y keeps it'
keys '?'
wait_screen 'Keys in the'
keys / finish
wait_screen '/finish_'
keys Enter
wait_screen 'keep HEAD as you resolved it'
keys y
wait_screen 'fewer commits'
wait_screen 'u takes the move back'
exit 0
