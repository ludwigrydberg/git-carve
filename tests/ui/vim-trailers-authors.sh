#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin's trailer menu, as the TUI's: a person trailer on a
# commit offers its author right after you, though no trailer names them
# yet, before the people of the history's trailers.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

echo a >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
echo b >>a.c
git add a.c
GIT_AUTHOR_NAME=Ann GIT_AUTHOR_EMAIL=ann@x git commit -q -m "drv: b" \
	-m "Reviewed-by: Cy <cy@x>"
echo c >>a.c
GIT_AUTHOR_NAME=Bob GIT_AUTHOR_EMAIL=bob@x git commit -q -a -m "drv: c"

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
keys 2G T
wait_screen "Add a trailer to $(git rev-parse HEAD | cut -c1-7)"
keys j Enter
wait_screen "Reviewed-by: who?"
wait_screen "Bob <bob@x>"
# author_line <text>: the screen line of text in the menu
author_line() { screen | grep -n "| $1 " | head -n 1 | cut -d: -f1; }
you=$(screen | grep -n 'T <t@t>  (you)' | cut -d: -f1)
[ -n "$you" ] && [ "$(author_line 'Bob <bob@x>')" = $((you + 1)) ] &&
	[ "$(author_line 'Cy <cy@x>')" = $((you + 2)) ] ||
	fail "not you, Bob, Cy: $(screen)"
keys j Enter
answer_rewrite
wait_screen "added to 1 commit: Reviewed-by: Bob <bob@x>"
[ "$(git log -1 --format=%B)" = "drv: c

Reviewed-by: Bob <bob@x>" ] || fail "message: $(git log -1 --format=%B)"
exit 0
