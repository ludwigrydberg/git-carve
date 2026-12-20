#!/bin/sh
# SPDX-License-Identifier: MIT
# The Message window of the Vim plugin during a split starts from the
# message of the commit split (serve-message-comment.sh). Its #define
# line is message, not comment, and c commits the first part with it.
CARVE_TEST_LAYOUT=default
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

echo a >a.c
echo b >b.c
commit_all base
echo a2 >>a.c
echo b2 >>b.c
printf 'drv: two things\n\nUse this value\n#define TIMEOUT 20\n' >"$tmp/msg"
carve stage-file a.c && carve stage-file b.c || fail stage
carve commit -F "$tmp/msg" >/dev/null || fail commit
carve split >/dev/null || fail split
carve stage-file a.c || fail "stage a part"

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
wait_screen "|#define TIMEOUT 20"
# an unedited template is no message, as in git
keys gg A ' first' Escape
wait_screen "|drv: two things first"
vim_focus files
keys c
wait_screen "committed"
[ "$(git log -1 --format=%B)" = "$(printf 'drv: two things first\n\nUse this value\n#define TIMEOUT 20')" ] ||
	fail "the first part: $(git log -1 --format=%B)"
exit 0
