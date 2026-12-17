#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin, as the TUI's list: a rewrite of more marked commits
# than the question names asks with a row under it for each commit that
# gets a new id, those chosen marked with *, the others "(only a new
# id)". n changes nothing and y rewrites the chosen ones only.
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
	git commit -q -a -m "drv: commit $n"
done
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

# vim_row <mark> <commit> <subject> [<note>]: a row under the question
vim_row() {
	screen | grep -q -F -- "$1 $(git rev-parse --short=7 "$2") $3$4" ||
		fail "no row $1 $2 $3$4: $(screen | tail -n 12)"
}

# HEAD, ~1, ~3 and ~4 marked, ~2 not
vim_focus series
keys m m j m m
wait_screen "4 commits marked"
keys gt
wait_screen "Add your Signed-off-by to 4 commits? 5 commits get new ids"
vim_row "*" HEAD "drv: commit 5"
vim_row "*" HEAD~1 "drv: commit 4"
vim_row " " HEAD~2 "drv: commit 3" "  (only a new id)"
vim_row "*" HEAD~3 "drv: commit 2"
vim_row "*" HEAD~4 "drv: commit 1"
keys n
wait_screen "nothing rewritten"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "n rewrote"
keys gt
wait_screen "5 commits get new ids"
keys y
wait_screen "signed off 4 commits"
for c in HEAD HEAD~1 HEAD~3 HEAD~4; do
	git log -1 --format=%B "$c" | grep -q '^Signed-off-by: T <t@t>$' ||
		fail "$c not signed: $(git log -1 --format=%B "$c")"
done
git log -1 --format=%B HEAD~2 | grep -q 'Signed-off-by' && fail "~2 signed"
exit 0
