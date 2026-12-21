#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin, as signoff-preview.sh: the question before a sign-off
# names only the commits that get it, and with every commit signed off
# there is no question.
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
for n in 1 2 3 4 5; do
	echo "$n" >>a.c
	if [ $n = 1 ]; then
		git commit -q -a -s -m "drv: commit $n"
	else
		git commit -q -a -m "drv: commit $n"
	fi
done
oldest=$(git rev-parse HEAD~4)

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
keys m m m m m
wait_screen "5 commits marked"
keys gt
wait_screen "Add your Signed-off-by to 4 commits? 4 commits get new ids"
wait_screen "y Confirm"
screen | awk '/ Signoff series/ { f = 1 } f { print } /y Confirm/ { exit }' |
	grep -q -F "$(git rev-parse --short=7 HEAD~4)" &&
	fail "the signed one named: $(screen)"
keys y
wait_screen "signed off 4 commits"
[ "$(git rev-parse HEAD~4)" = "$oldest" ] || fail "the oldest rewritten"
keys gg j
keys m m m m m
wait_screen "5 commits marked"
tip=$(git rev-parse HEAD)
keys gt
wait_screen "they are signed off"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "rewritten again"
exit 0
