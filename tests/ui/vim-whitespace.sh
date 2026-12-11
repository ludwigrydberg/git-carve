#!/bin/sh
# SPDX-License-Identifier: MIT
# gl in the Vim plugin shows whitespace in the diff window as Vim's list
# does, a tab as > and a trailing space as . (an arrow and a dot with
# UTF-8), and gl again hides it.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

printf 'a\n' >f.c
commit_all base
printf 'a\n\tint tab;\nend  \n' >f.c

plugin=$(cd "$TESTS_DIR/../vim" && pwd)
tmux_sock
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	--cmd 'set ttimeout ttimeoutlen=50' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Series: work tree" 150

vim_focus diff
keys g l
wait_screen "whitespace shown: a tab as >, a trailing space as ."
keys : "echo 'list ' .. &l:list .. ' ' .. &l:listchars" Enter
wait_screen "list 1 tab:> ,trail:."
keys g l
wait_screen "whitespace not shown"
keys : "echo 'list ' .. &l:list" Enter
wait_screen "list 0"
