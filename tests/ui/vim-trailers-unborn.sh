#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin's trailer menu in a repository without commits, as the
# TUI's: you as the only person where your name and email are set, else
# Name <email> asked at once, which Esc cancels. Fixes offers no list of
# commits.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo
echo a >a.c
msg=$(git rev-parse --git-path CARVE_MESSAGE)
plugin=$(cd "$TESTS_DIR/../vim" && pwd)
tmux_sock
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT

# vim_unborn <env>: Vim with the plugin on the repository, with env
vim_unborn() {
	tmux -L "$TMUX_SOCK" kill-server 2>/dev/null
	tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
		"$1 LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
		--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
		--cmd 'set ttimeout ttimeoutlen=50' \
		-c 'runtime plugin/carve.vim' -c Carve" ||
		fail "tmux new-session"
	wait_screen "Series: " 150
	vim_focus series
	keys 1G T
	wait_screen "Add a trailer to the message being written"
	keys j Enter
}

# you, as the only person
vim_unborn ""
wait_screen "Reviewed-by: who?"
wait_screen "T <t@t>  (you)"
screen | grep -q "bad revision" && fail "git log of HEAD: $(screen)"
keys Enter
wait_screen "added Reviewed-by"
[ "$(cat "$msg")" = "
Reviewed-by: T <t@t>" ] || fail "draft: $(cat "$msg")"

# Fixes: no list of commits to offer, and Enter on nothing leaves it
keys T
wait_screen "Add a trailer to the message being written"
keys k k k k Enter
wait_screen "Fixes: a commit:"
screen | grep -q "choose from a list" && fail "a list offered: $(screen)"
keys Enter
# the prompt stays on the command line until something else is shown
keys ':echo "after"' Enter
wait_screen "after"
screen | grep -q "which commit?" && fail "a list opened: $(screen)"
[ "$(cat "$msg")" = "
Reviewed-by: T <t@t>" ] || fail "draft changed: $(cat "$msg")"
rm -f "$msg"

# nobody: typing at once, and Esc writes nothing
vim_unborn "GIT_COMMITTER_NAME= GIT_COMMITTER_EMAIL= EMAIL="
wait_screen "Reviewed-by: Name <email>:"
keys Escape
wait_gone "Name <email>:"
[ ! -s "$msg" ] || fail "draft written: $(cat "$msg")"
exit 0
