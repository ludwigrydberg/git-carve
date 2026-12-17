#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin, as the TUI: a yes holds for the HEAD its question was
# asked at. When a commit from elsewhere moves HEAD while the question
# before a rewrite is open, y refuses with nothing done and no undo
# entry, instead of rewriting commits the question never named.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

echo base >a.c
echo x >b.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
echo b >>a.c
git commit -q -a -s -m "drv: signed"
echo c >>a.c
git commit -q -a -m "drv: not signed"
echo d >>a.c
git commit -q -a -s -m "drv: on top"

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

vim_focus series
keys j
wait_screen "Series: ~1  ! no Signed-off-by"
keys gt
wait_screen 'drv: not signed"? 2 commits get new ids'
# a commit from elsewhere while the question is open
echo y >>b.c
git add b.c
git commit -q -m "drv: elsewhere"
before=$(state)
undos=$(undo_count)
keys y
wait_screen "HEAD moved while the question was open: nothing done"
assert_eq "$(state)" "$before"
assert_eq "$(undo_count)" "$undos"
[ "$(git log -1 --format=%B HEAD~2)" = "drv: not signed" ] ||
	fail "signed off: $(git log -1 --format=%B HEAD~2)"
exit 0
