#!/bin/sh
# SPDX-License-Identifier: MIT
# Squash into in the Vim plugin, as in the TUI. m in the Series pane marks
# commits (+ on the row), Esc clears the marks, and gs squashes the marked
# commits into an older one chosen in a menu that starts on the commit
# below them. No to the question keeps the message of that commit, yes
# edits all of them in a buffer that :w applies. With nothing marked gs
# takes the commit under the cursor. u undoes it, and the tip keeps its
# tree.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

i=1
while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
edit "l 10" "l 10 A"
commit_all "A: one"
edit "l 20" "l 20 B"
commit_all "B: two"
edit "l 30" "l 30 C"
commit_all "C: three"
edit "l 35" "l 35 D"
commit_all "D: four"
tip=$(git rev-parse HEAD)
tree=$(tree_of HEAD)

plugin=$(cd "$TESTS_DIR/../vim" && pwd)
TMUX_SOCK="carve-test-$$"
unset TMUX
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Series: HEAD" 150

# m marks D (row 2, under the work tree), Esc clears the marks
vim_focus series
keys 2G m
wait_screen '1 commit marked'
screen | grep -q -E '[* ]\+HEAD +[0-9a-f]+ D: four' || fail "no +: $(screen)"
keys Escape
wait_screen 'marks cleared'
screen | grep -q -E '[* ]\+HEAD' && fail "Esc kept the mark"

# D and B marked, into A, with A's message
keys 2G m j m
wait_screen '2 commits marked'
keys gs
wait_screen 'Squash 2 commits into which commit?'
screen | grep -q -E '~3 +[0-9a-f]+ A: one' || fail "A not listed: $(screen)"
keys Enter
wait_screen 'Edit all the messages together?'
keys n
wait_screen 'squashed 2 commits into'
[ "$(series_subjects)" = "C: three|A: one|" ] || fail "into A: $(series_subjects)"
[ "$(tree_of HEAD)" = "$tree" ] || fail "into A: the tip changed"
screen | grep -q -E '[* ]\+(HEAD|~[0-9])' && fail "marks left after the squash"
keys u
wait_screen 'undid squash-into'
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "undo: $(series_subjects)"

# nothing marked: the cursor's D, into C below it, both messages edited
vim_focus series
keys 2G gs
wait_screen 'Squash 1 commit into which commit?'
keys Enter
wait_screen 'Edit all the messages together?'
keys y
wait_screen '(:w applies it'
screen | grep -q '^C: three' || fail "no message of C: $(screen)"
screen | grep -q '^D: four' || fail "no message of D: $(screen)"
keys ggdG i 'C and D' Escape ':w' Enter
wait_screen 'squashed 1 commit into'
[ "$(series_subjects)" = "C and D|B: two|A: one|" ] || fail "into C: $(series_subjects)"
[ "$(tree_of HEAD)" = "$tree" ] || fail "into C: the tip changed"
exit 0
