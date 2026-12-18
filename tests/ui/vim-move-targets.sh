#!/bin/sh
# SPDX-License-Identifier: MIT
# The commits t offers in the Vim plugin, as in the TUI: the series
# only, not the published base, and with every commit published a
# message instead of a menu.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

printf 'a\n' >a.c
commit_all "drv: base"
git tag v0
printf 'a\nb\n' >a.c
commit_all "drv: one"
printf 'a\nb\nc\n' >a.c
commit_all "drv: two"
printf 'A\nb\nc\n' >a.c

plugin=$(cd "$TESTS_DIR/../vim" && pwd)
tmux_sock
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT

# vim_targets: Vim with the plugin, t on a.c in the Files pane
vim_targets() {
	tmux -L "$TMUX_SOCK" kill-server 2>/dev/null
	tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
		"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
		--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
		--cmd 'set ttimeout ttimeoutlen=50' \
		-c 'runtime plugin/carve.vim' -c Carve" ||
		fail "tmux new-session"
	wait_screen "Series: " 150
	vim_focus files
	wait_screen "M a.c"
	keys gg '/M a.c' Enter t
}

vim_targets
wait_screen "Move all changes of a.c into which commit?"
wait_screen "drv: two"
# the menu's rows end at its border (|), the Series pane's do not
screen | grep -q -E '[0-9a-f]{7} drv: one +\|' || fail "no drv: one: $(screen)"
screen | grep -q -E '[0-9a-f]{7} drv: base +\|' && fail "the base offered: $(screen)"
keys Escape
wait_gone "which commit?"

# all published: no menu, a message
git tag v1
vim_targets
wait_screen "no commit to move into: all of HEAD's history is published"
screen | grep -q "which commit?" && fail "a menu opened: $(screen)"
exit 0
