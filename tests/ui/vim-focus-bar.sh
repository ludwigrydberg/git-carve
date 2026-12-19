#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin, as the TUI's bar: the status line of the window in
# focus ends with the keys that act there and what they do, the keys as
# bound. The other windows show none. gm shows on a line with a pair
# only. Where the window is narrow whole keys go from the end, ?: keys
# the last.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

printf 'a\nb\nc\n' >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
echo d >>a.c
commit_all "drv: one"
printf 'a\nB\nc\nd\n' >a.c

plugin=$(cd "$TESTS_DIR/../vim" && pwd)
tmux_sock
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 160 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	--cmd 'set ttimeout ttimeoutlen=50' \
	--cmd 'let g:carve_keys = {\"undo\": \"U\"}' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Series: " 150

# vim_bar <pane> <title> <keys>: focus the pane, then its status line
vim_bar() {
	vim_focus "$1"
	wait_screen "$3"
	screen | grep -F -- "$2" | grep -q -F -- "$3" ||
		fail "$1: $(screen | grep -F -- "$2")"
	[ "$(screen | grep -c -F -- '?: keys')" = 1 ] ||
		fail "$1: keys in another window: $(screen | grep -F -- '?: keys')"
}

vim_focus series
keys F5 gg
wait_screen "Series: work tree"
vim_bar series "Series: work tree" "c: commit  U: undo  ?: keys"
# gm on a changed line with a pair only
vim_focus diff
keys gg
vim_bar diff "Unstaged  a.c" "Space: stage line  t: move  U: undo  ?: keys"
keys /-b Enter
vim_bar diff "Unstaged  a.c" \
	"Space: stage line  gm: pair  t: move  U: undo  ?: keys"
vim_bar files " Files" "Enter: stage file  d: discard file  U: undo  ?: keys"
vim_focus series
keys j
wait_screen "Series: HEAD"
vim_bar series "Series: HEAD" "r: reword  s: split  E: open  U: undo  ?: keys"
vim_bar diff "Commit HEAD" "Space: take out  t: move  d: drop  U: undo  ?: keys"

# narrow: whole keys go from the end before ?: keys, none cut in a label
tmux -L "$TMUX_SOCK" resize-window -t t -x 60
vim_focus series
wait_screen "Series: HEAD"
line=$(screen | grep -F -- "Series: HEAD")
case $line in
*"E: open  ?: keys"*) ;;
*) fail "narrow: not whole keys with ?: keys last: $line" ;;
esac
echo "$line" | grep -q -E '[<>]|U: undo' && fail "narrow: a label cut: $line"
exit 0
