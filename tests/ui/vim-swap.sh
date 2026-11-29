#!/bin/sh
# SPDX-License-Identifier: MIT
# The buffers of the Vim plugin have no swap file. Their names are the same
# in every repository (carve://.../diff is diff.swp), so the swap file a
# Vim left made :Carve in another Vim stop at the ATTENTION prompt.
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

# a swap file of the diff buffer, left by a Vim that was killed (one that
# still runs leaves one Vim cannot read, of any repository)
mkdir "$tmp/swap"
vim -Nu NONE -es --cmd "set directory=$tmp/swap" -c "edit carve://$PWD/diff" \
	-c 'call setline(1, "x")' -c preserve -c 'sleep 60' </dev/null &
left=$!
n=0
while [ -z "$(ls "$tmp/swap")" ]; do
	n=$((n + 1)) && [ $n -lt 200 ] || fail "no swap file to leave"
	sleep 0.1
done
kill -9 $left
wait $left 2>/dev/null

TMUX_SOCK="carve-test-$$"
unset TMUX
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'set directory=$tmp/swap' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Series: work tree" 150
wait_screen "+l2"
screen | grep -q "ATTENTION" && fail "the swap file of another Vim: $(screen)"
exit 0
