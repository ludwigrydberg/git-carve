#!/bin/sh
# SPDX-License-Identifier: MIT
# In the Vim plugin as in the TUI (undo-commit-message.sh): u after c
# puts the message of the commit back in the Message window, to commit
# with again.
CARVE_TEST_LAYOUT=default
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

echo a >a.c
commit_all base
echo b >>a.c
git add a.c

plugin=$(cd "$TESTS_DIR/../vim" && pwd)
tmux_sock
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 120 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Series: " 150

vim_focus message
keys i 'drv: from vim' Escape
wait_screen "drv: from vim"
vim_focus files
keys c
wait_screen "committed"
[ "$(git log -1 --format=%s)" = "drv: from vim" ] ||
	fail "not committed: $(git log -1 --format=%s)"
# the Message window right of Series is empty again
screen | grep -q -F '|drv: from vim' && fail "message kept: $(screen)"
keys u
wait_screen "undid"
[ "$(git log -1 --format=%s)" = base ] || fail "not undone"
wait_screen "|drv: from vim"
exit 0
