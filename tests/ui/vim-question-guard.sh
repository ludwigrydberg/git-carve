#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin's yes to a move, as the TUI's: refused with nothing done
# when HEAD went to another branch or the index changed while the
# question was open (the server's again holds them), also with an index
# without its checksum.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo
sh "$TESTS_DIR/demo/sensor.sh" "$tmp/sensor"
cd "$tmp/sensor" || fail "no fixture"
plugin=$(cd "$TESTS_DIR/../vim" && pwd)
tmux_sock
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT

# vguard_tips: every branch, where it points, and HEAD's branch
vguard_tips() {
	git for-each-ref --format='%(refname) %(objectname)' refs/heads
	git symbolic-ref -q HEAD || echo detached
}
# vguard_ask: Vim with the plugin, t on sensor.c up to the question
vguard_ask() {
	tmux_sock
	tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
		"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
		--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
		--cmd 'set ttimeout ttimeoutlen=50' \
		-c 'runtime plugin/carve.vim' -c Carve" ||
		fail "tmux new-session"
	wait_screen "Series: " 150
	vim_focus files
	wait_screen "M sensor.c"
	keys gg '/M sensor.c' Enter t
	wait_screen "which commit?"
	keys Enter
	wait_screen "2 commits get new ids"
}

vguard_ask
git switch -q -c other
tips=$(vguard_tips)
keys y
wait_screen "HEAD went to another branch while the question was open"
[ "$(vguard_tips)" = "$tips" ] || fail "branch: the branches changed"
[ -z "$(carve undo --list 2>&1)" ] || fail "branch: an undo entry"
git switch -q main

vguard_ask
echo u >unrelated
git add unrelated
staged=$(git write-tree)
keys y
wait_screen "the index changed while the question was open"
[ "$(git write-tree)" = "$staged" ] || fail "index: the index changed"
[ "$(git rev-parse HEAD)" = 0119864fadb56408e3fae0d8be6a09bce3693c58 ] ||
	fail "index: HEAD moved"
[ -z "$(carve undo --list 2>&1)" ] || fail "index: an undo entry"

# the same with an index without its checksum
git rm -q --cached unrelated
rm unrelated
if index_setup skiphash; then
	vguard_ask
	echo u >unrelated
	git add unrelated
	staged=$(git write-tree)
	keys y
	wait_screen "the index changed while the question was open"
	[ "$(git write-tree)" = "$staged" ] || fail "skiphash: the index changed"
	[ "$(git rev-parse HEAD)" = 0119864fadb56408e3fae0d8be6a09bce3693c58 ] ||
		fail "skiphash: HEAD moved"
	[ -z "$(carve undo --list 2>&1)" ] || fail "skiphash: an undo entry"
else
	echo "skiphash: not in $(git version)"
fi
exit 0
