#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin starts in Series with a diff shown: the unstaged changes
# of the work tree, else its staged ones, else HEAD with its message. Tab
# goes Series, Message, Diff, Files and Shift-Tab back, and F5 keeps the
# pane and the row.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
SERVE=$TESTS_DIR/../git-carve-serve
plugin=$(cd "$TESTS_DIR/../vim" && pwd)
# as it starts for users, not in the layout of the other tests
CARVE_TEST_LAYOUT=default
new_repo

printf 'a 1\na 2\n' >a.c
printf 'b 1\n' >b.c
commit_all base
printf 'a 1\na 2 HEAD\n' >a.c
commit_all "drv: head"

TMUX_SOCK="carve-test-$$"
unset TMUX
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT

# open_carve: Vim with :Carve in the repository
open_carve() {
	tmux -L "$TMUX_SOCK" kill-server 2>/dev/null
	tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
		"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
		--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
		-c 'runtime plugin/carve.vim' -c Carve" ||
		fail "tmux new-session"
	wait_screen " Series: " 150
}

# in_pane <name>: the window with the cursor is the pane's, asked with a
# number of its own so that an earlier answer does not count
asked=0
in_pane() {
	asked=$((asked + 1))
	keys ":echo 'in $asked ' .. fnamemodify(bufname(), ':t')" Enter
	wait_screen "in $asked $1"
}

# a clean tree: HEAD, its diff and its message
open_carve
in_pane series
wait_screen "* HEAD "
wait_screen "Commit HEAD: a.c"
wait_screen "+a 2 HEAD"
wait_screen "Message of HEAD"
wait_screen "drv: head"
# the whole round each way
for p in message diff files series; do
	keys Tab
	in_pane $p
done
for p in files diff message series; do
	keys BTab
	in_pane $p
done
# F5 keeps the pane and the commit shown
keys F5
in_pane series
wait_screen "* HEAD "

# only staged changes: the work tree with the staged diff
printf 'b 1 S\n' >b.c
git add b.c
open_carve
in_pane series
wait_screen "*  work tree"
wait_screen "Diff (staged): b.c"
wait_screen "+b 1 S"

# unstaged changes too: the unstaged diff
printf 'a 1 U\na 2 HEAD\n' >a.c
open_carve
in_pane series
wait_screen "*  work tree"
wait_screen "Diff (unstaged): a.c"
wait_screen "+a 1 U"
# F5 in Files keeps Files and its row
keys Tab Tab Tab
in_pane files
keys F5
in_pane files
wait_screen "Diff (unstaged): a.c"
exit 0
