#!/bin/sh
# SPDX-License-Identifier: MIT
# E in the Vim plugin opens the whole work-tree file in a tab, as in the
# TUI. In the Series pane it lists the commit's files, / filters them,
# and the chosen one opens at the first line the commit changed, followed
# to the work tree by the server.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

seq 1 20 >a
seq 1 5 >b
commit_all one
sed 's/^5$/five/' a >x && mv x a
sed 's/^3$/three/' b >x && mv x b
commit_all two
{ printf 'x\ny\n'; cat a; } >x && mv x a
commit_all three

plugin=$(cd "$TESTS_DIR/../vim" && pwd)
tmux_sock
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	--cmd 'set ttimeout ttimeoutlen=50' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Series: HEAD" 150

# where the tab is: its file and line
where() {
	keys : "echo 'at ' .. expand('%:t') .. ':' .. line('.')" Enter
	wait_screen "at $1"
	keys : tabclose Enter
}

# commit two, its second row below the work tree: a's line 5 is line 7 now
vim_focus series
keys 3G E
wait_screen "Open a file of the commit whole"
keys Enter
where a:7
# / filters the list
vim_focus series
keys 3G E
wait_screen "Open a file of the commit whole"
keys / b Enter
wait_screen "(filter: b)"
keys Enter
where b:3
