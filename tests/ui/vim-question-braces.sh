#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin, as question-braces.sh: a question shows a subject or a
# path as it is, and the key of the undo hint at its end is Vim's.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

echo base >a.c
echo b >'{undo}.c'
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
git commit -q --allow-empty -m "d: {undo}{help}"
git commit -q --allow-empty -m "drv: on top"
echo changed >>'{undo}.c'
tip=$(git rev-parse HEAD)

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

vim_focus series
keys gg j j gt
wait_screen "Add your Signed-off-by to $(git rev-parse --short=7 HEAD~1) \"d: {undo}{help}\"? 2 commits get new ids"
keys n
wait_screen "nothing rewritten"
vim_focus files
keys gg j
wait_screen "{undo}.c"
keys d
wait_screen "Discard all unstaged changes of {undo}.c? (u undoes it)"
keys n
wait_screen "not discarded"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "rewritten"
[ "$(tail -n 1 '{undo}.c')" = changed ] || fail "discarded"
exit 0
