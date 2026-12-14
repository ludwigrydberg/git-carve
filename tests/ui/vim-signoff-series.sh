#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin marks with ! a commit of the series without your
# Signed-off-by, as the TUI, and the Series title says what is wrong with
# the commit shown. gt signs off the commit under the cursor after a
# question that names it and says how many commits get new ids, n changes
# nothing, and u takes it back.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

echo base >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
echo b >>a.c
git commit -q -a -s -m "drv: signed"
echo c >>a.c
git commit -q -a -m "drv: not signed"
echo d >>a.c
git commit -q -a -s -m "drv: on top"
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
wait_screen "Series: HEAD" 150

screen | grep -q -E '[* ]!~1 +[0-9a-f]+ drv: not signed' ||
	fail "not signed not marked: $(screen)"
screen | grep -q -E '[* ] ~2 +[0-9a-f]+ drv: signed' ||
	fail "signed marked: $(screen)"

vim_focus series
keys j
wait_screen "Series: ~1  ! no Signed-off-by"
keys gt
wait_screen 'drv: not signed"? 2 commits get new ids'
keys n
wait_screen "nothing rewritten"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "n rewrote"
keys gt
wait_screen 'drv: not signed"? 2 commits get new ids'
keys y
wait_screen "signed off 1 commit"
screen | grep -q -E '[* ]!~1' && fail "still marked: $(screen)"
[ "$(git log -1 --format=%B HEAD~1)" = "drv: not signed

Signed-off-by: T <t@t>" ] || fail "message: $(git log -1 --format=%B HEAD~1)"
[ "$(git rev-parse HEAD~2)" = "$(git rev-parse "$tip~2")" ] ||
	fail "~2 rewritten"
keys u
wait_screen "undid signoff"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "undo: not the old tip"
