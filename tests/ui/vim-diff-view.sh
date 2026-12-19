#!/bin/sh
# SPDX-License-Identifier: MIT
# Where the diff cursor and the view go in the Vim plugin, by the same
# rules as the TUI (diff-view.sh):
# - a file seen for the first time starts at its first change
# - Space goes on to the next change, out of the bottom third of the
#   window, with the line staged still in view
# - u goes to what the undo brought back
# - back from editing the file in its tab the cursor is on the same line
#   at the same height
# - more context shows the cursor's hunk whole, less keeps the line
# - a file the cursor comes back to shows where it was left, also by } {
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo
# written for all files shown at the start, no longer the default
git config carve.allFiles true

i=1
while [ $i -le 300 ]; do echo "line $i"; i=$((i + 1)); done >a.c
cp a.c b.c
commit_all base
for f in a.c b.c; do
	awk -v f=$f '{ if (NR % 30 == 0) print f " changed " NR; else print }' \
		$f >x && mv x $f
done

plugin=$(cd "$TESTS_DIR/../vim" && pwd)
tmux_sock
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Unstaged  a.c  1/2  +10 -10  [all files]" 150

# cur: the diff cursor as "<window row> <window height> <text>"
cur() {
	rm -f "$tmp/cur"
	vim_focus diff
	keys ":call writefile([winline() .. ' ' .. winheight(0) .. ' ' .. getline('.')], '$tmp/cur')" Enter
	_n=$WAIT_TRIES
	while [ ! -s "$tmp/cur" ] && [ "$_n" -gt 0 ]; do
		sleep 0.1
		_n=$((_n - 1))
	done
	cat "$tmp/cur"
}

# vim_on_cursor <regex>: the cursor's line matches
vim_on_cursor() {
	_c=$(cur)
	echo "$_c" | grep -q -- "$1" || fail "cursor not on '$1' but '$_c'"
}

# vim_out_of_bottom: the cursor is not in the bottom third of the window
vim_out_of_bottom() {
	cur >"$tmp/rows"
	read -r _r _h _ <"$tmp/rows"
	[ "$_r" -le $((_h - _h / 3)) ] ||
		fail "cursor at row $_r of $_h, in the bottom third"
}

# first visit: the first change
vim_on_cursor " -line 30$"

vim_focus diff
keys '/a.c changed 240' Enter
vim_on_cursor "+a.c changed 240"

# Space: on to the next change, what follows in view, line 240 in view
keys Space
wait_screen "staged a.c"
vim_on_cursor " -line 270$"
vim_out_of_bottom
wait_screen " 240  a.c changed 240"

# u: on what came back
keys u
wait_screen "undid"
vim_on_cursor "+a.c changed 240"
at=$(cur)

# e opens the file in a tab, an edit there, and back
keys e
wait_screen "a.c changed 240"
keys ':255s/.*/edited 255/' Enter ':w' Enter ':tabclose' Enter
wait_screen "+edited 255"
[ "$(cur)" = "$at" ] || fail "the cursor moved from '$at' to '$(cur)'"

# more context: the same line, its hunk whole in view
keys + + +
wait_screen "[-U6]"
vim_on_cursor "+a.c changed 240"
wait_screen "@@ -234,13 +234,13 @@"
wait_screen " 246  246  line 246"
keys - - -
wait_gone "[-U6]"
vim_on_cursor "+a.c changed 240"

# b.c starts at its first change, a.c is where it was left
vim_focus files
keys j
wait_screen "Unstaged  b.c"
vim_on_cursor " -line 30$"
vim_focus files
keys k
wait_screen "Unstaged  a.c"
vim_on_cursor "+a.c changed 240"

# } and { go to a file where it was left
vim_focus diff
keys '}'
wait_screen "Unstaged  b.c"
vim_on_cursor " -line 30$"
keys '{'
wait_screen "Unstaged  a.c"
vim_on_cursor "+a.c changed 240"

# past the first file { goes on from the last, and } the other way, as the
# TUI, also in the view of one file
keys '{'
wait_screen "from the last file"
wait_screen "Unstaged  b.c  2/2  +10 -10  [all files]"
keys '}'
wait_screen "from the first file"
# a.c has a line more since its edit
wait_screen "Unstaged  a.c  1/2  +11 -11  [all files]"
keys g D
wait_screen "one file"
wait_gone "[all files]"
keys '}'
wait_screen "Diff (unstaged): b.c  2/2  +10 -10"
keys '}'
wait_screen "from the first file"
wait_screen "Diff (unstaged): a.c  1/2  +11 -11"
