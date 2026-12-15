#!/bin/sh
# SPDX-License-Identifier: MIT
# T in the Vim plugin opens the trailer menu, as in the TUI. On a commit
# of the Series pane a person is chosen among those of the history's
# trailers, and on the work tree a Link goes into the message being
# written in the Message pane, kept as its draft. u undoes it on commits.
# The last entry tidies the block, on commits after the server's question.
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
git commit -q -a -m "drv: b

Reviewed-by: Ann <ann@x>"
echo c >>a.c
git commit -q -a -s -m "drv: c"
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

vim_focus series
keys 2G T
wait_screen "Add a trailer to $(git rev-parse HEAD | cut -c1-7)"
keys j j Enter
wait_screen "Tested-by: Name <email>, or part of a name"
keys a n Enter
wait_screen "Tested-by: who?"
keys Enter
answer_rewrite
wait_screen "added to 1 commit: Tested-by: Ann <ann@x>"
[ "$(git log -1 --format=%B)" = "drv: c

Signed-off-by: T <t@t>
Tested-by: Ann <ann@x>" ] || fail "HEAD: $(git log -1 --format=%B)"
# tidy it from the last entry, after the server's question
keys 2G T
wait_screen "Tidy the trailers: in order"
keys k Enter
wait_screen "Tidy the trailers of 1 commit as below?"
keys y
wait_screen "tidied the trailers of 1 commit"
[ "$(git log -1 --format=%B)" = "drv: c

Tested-by: Ann <ann@x>
Signed-off-by: T <t@t>" ] || fail "tidy: $(git log -1 --format=%B)"
keys u
wait_screen "undid trailer-tidy"
keys u
wait_match "undid trailer$" || fail "no second undo: $(screen)"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "undo: not the old tip"

# Reviewed-by with nothing typed: you first, marked (you) on the screen
# only
keys 2G T
wait_screen "Add a trailer to $(git rev-parse HEAD | cut -c1-7)"
keys j Enter
wait_screen "Reviewed-by: Name <email>, or part of a name"
keys Enter
wait_screen "Reviewed-by: who?"
wait_screen "T <t@t>  (you)"
you=$(screen | grep -n 'T <t@t>  (you)' | cut -d: -f1)
ann=$(screen | grep -n 'Ann <ann@x>' | tail -n 1 | cut -d: -f1)
[ "$you" -lt "$ann" ] || fail "you are not first: $(screen)"
keys Enter
answer_rewrite
wait_screen "added to 1 commit: Reviewed-by: T <t@t>"
[ "$(git log -1 --format=%B)" = "drv: c

Signed-off-by: T <t@t>
Reviewed-by: T <t@t>" ] || fail "HEAD: $(git log -1 --format=%B)"
keys u
wait_match "undid trailer$" || fail "undo: $(screen)"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "undo: not the old tip"

# the work tree row: into the message being written
keys 1G T
wait_screen "Add a trailer to the message being written"
keys k k k Enter
wait_screen "Link:"
keys "https://lore/x" Enter
wait_screen "added Link"
wait_screen "Link: https://lore/x"
[ "$(cat "$(git rev-parse --git-path CARVE_MESSAGE)")" = "
Link: https://lore/x" ] ||
	fail "draft: $(cat "$(git rev-parse --git-path CARVE_MESSAGE)")"
