#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin, as the TUI's menu after g: g and no second key within
# 'timeoutlen' opens a popup of the keys that follow g in the window in
# focus and what each does, the keys as bound. A key of the popup runs
# its action, another one is Vim's own (gg), and Esc closes it. g typed
# on at once is no menu, and the keys after it keep their order.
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
echo e >b.c
git add b.c

plugin=$(cd "$TESTS_DIR/../vim" && pwd)
tmux_sock
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 160 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	--cmd 'set ttimeout ttimeoutlen=50 timeoutlen=200' \
	--cmd 'let g:carve_keys = {\"all-files\": \"gF\"}' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Series: " 150

# cur_line: the line of the cursor in the window in focus
cur_line() {
	rm -f "$tmp/cur"
	keys ":call writefile([line('.')], '$tmp/cur')" Enter
	n=0
	while [ ! -s "$tmp/cur" ]; do
		[ $n -lt 50 ] || fail "no line written"
		sleep 0.1
		n=$((n + 1))
	done
	cat "$tmp/cur"
}

# menu_row <key> <text>: a row of the popup
menu_row() {
	screen | grep -q -F "$1  $2" || fail "no $1 $2: $(screen | tail -n 14)"
}

# Series: its keys, not those of a diff
vim_focus series
keys F5
wait_screen "Series: work tree"
keys g
wait_screen "Keys in the Series pane after g"
menu_row gs "squash commits into an older one"
menu_row gt "your Signed-off-by on a commit or the marked ones"
screen | grep -q -F "gm  mark" && fail "gm in Series: $(screen | tail -n 14)"
# by letter, lower case first, without Vim's own gg
[ "$(screen | sed -n 's/^[^a-zA-Z]*\(g[a-zA-Z]\)  .*/\1/p' | tr '\n' ' ')" = \
	"gp gR gs gS gt gT " ] || fail "order: $(screen | tail -n 10)"
keys Escape
wait_gone "after g"

# the diff: the rebound key, run from the menu
vim_focus diff
keys g
wait_screen "Keys in the diff after g"
menu_row gm "mark a changed line and its pair"
menu_row gF "one file at a time, or the diffs of all files"
screen | grep -q -F "gD  " && fail "gD listed: $(screen | tail -n 14)"
before=$(screen | grep -E "Diff \(|Unstaged  ")
keys F
wait_gone "after g"
n=0
while [ "$(screen | grep -E "Diff \(|Unstaged  ")" = "$before" ]; do
	[ $n -lt 50 ] || fail "gF did not run: $(screen | grep -E "Diff \(|Unstaged  ")"
	sleep 0.1
	n=$((n + 1))
done

# g from the menu is Vim's gg, to the first line
keys G
[ "$(cur_line)" -gt 1 ] || fail "G stayed on line 1"
keys g
wait_screen "after g"
keys g
wait_gone "after g"
[ "$(cur_line)" = 1 ] || fail "gg: not on line 1"

# typed on at once: no menu, Vim's gg, before the keys after it
keys G
[ "$(cur_line)" -gt 1 ] || fail "G stayed on line 1"
keys ggj
[ "$(cur_line)" = 2 ] || fail "ggj: not on line 2"
screen | grep -q "after g" && fail "a menu for gg: $(screen | tail -n 14)"
exit 0
