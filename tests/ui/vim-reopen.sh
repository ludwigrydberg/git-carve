#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin opens again after its panes were closed one by one with
# :q, which leaves their buffers: :Carve builds a new view without errors
# from the old buffers' autocommands.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
SERVE=$TESTS_DIR/../git-carve-serve
plugin=$(cd "$TESTS_DIR/../vim" && pwd)
new_repo

echo l >a.c
commit_all base
echo l2 >>a.c

TMUX_SOCK="carve-test-$$"
unset TMUX
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Series: work tree" 150
# every pane closed with :q, back in the first tab
keys ":while exists('t:carve') | quit | endwhile" Enter
wait_gone "Series: work tree"
keys : Carve Enter
wait_screen "Series: work tree"
wait_screen "+l2"
screen | grep -q "Error detected" && fail "an error on :Carve: $(screen)"
exit 0
