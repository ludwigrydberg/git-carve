#!/bin/sh
# SPDX-License-Identifier: MIT
# One file at a time in the Vim plugin as in the TUI (one-file.sh): the
# rows at the ends of the diff name the files before and after it with
# the key and the place, (wrap) where } or { goes round, and are no lines
# the cursor can stand on. The title has the place, the counts and the
# keys, shorter in a narrow window, at last with the name cut. j stays
# in the file.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

echo a >a.c
i=1
while [ $i -le 80 ]; do echo "b $i"; i=$((i + 1)); done >b.c
echo c >c.c
commit_all base
echo a2 >>a.c
sed 's/^b /B /' b.c >b.new && mv b.new b.c
echo c2 >>c.c
state0=$(state)
plugin=$(cd "$TESTS_DIR/../vim" && pwd)

# vof_start <width> <locale>: the plugin in a window that wide
vof_start() {
	tmux_sock
	tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x "$1" -y 30 -s t \
		"LC_ALL=$2 TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
		--cmd 'let g:carve_serve = \"$SERVE\"' \
		--cmd 'filetype plugin on' \
		-c 'runtime plugin/carve.vim' -c Carve" ||
		fail "tmux new-session"
}

# vof_stop: vim and its tmux server gone
vof_stop() {
	tmux -L "$TMUX_SOCK" kill-server 2>/dev/null
}
trap 'vof_stop; cleanup_tmp' EXIT

vof_start 140 C
# beside the key bar the key names go
wait_screen "Diff (unstaged): a.c  1/3  +1 -0  {}" 150
screen | grep -q 'all files' && fail "all files at the start: $(screen)"
wait_screen "^ {  3/3  c.c  (wrap)"
wait_screen "v }  2/3  b.c"
vim_focus diff
# j held stays in the file
tmux -L "$TMUX_SOCK" send-keys -t t -l jjjjjjjjjjjjjjjjjjjj
wait_screen "Diff (unstaged): a.c  1/3"
keys '}'
wait_screen "Diff (unstaged): b.c  2/3  +80 -80  {}"
wait_screen "^ {  1/3  a.c"
keys '}'
wait_screen "Diff (unstaged): c.c  3/3"
wait_screen "v }  1/3  a.c  (wrap)"
[ "$(state)" = "$state0" ] || fail "navigation changed something"
vof_stop

# narrow: the key names and the keys and the label go, arrows in UTF-8
vof_start 70 C.UTF-8
wait_screen "Unstaged  a.c  1/3  +1 -0" 150
wait_screen "▼ }  2/3  b.c"
vof_stop

# a long name is cut so that the place and the view options stay
mkdir -p aa/drivers/net
echo d >aa/drivers/net/ethernet_driver_main.c
git add aa
echo d2 >>aa/drivers/net/ethernet_driver_main.c
vof_start 80 C
wait_screen "a.c  1/4" 150
vim_focus diff
keys '}' w
wait_screen "2/4  [-w: view only]"
screen | grep -q 'U  ethernet_[a-z_]*>  2/4  \[-w: view only\]' ||
	fail "long name not cut: $(screen)"
vof_stop
git reset -q
rm -r aa

# an only file: no rows
git checkout -q -- b.c c.c
vof_start 140 C
wait_screen "Diff (unstaged): a.c  +1 -0" 150
screen | grep -q -E '\^ \{|v \}' && fail "rows for an only file: $(screen)"
exit 0
