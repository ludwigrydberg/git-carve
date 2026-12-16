#!/bin/sh
# SPDX-License-Identifier: MIT
# A person trailer with nobody to list, no name and email set and no
# trailers in the history, asks at once for Name <email> instead of
# showing a list with only the row to type someone else.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

echo a >a.c
commit_all base
echo b >>a.c

TUI_ENV="GIT_COMMITTER_NAME= GIT_COMMITTER_EMAIL= EMAIL="
tui_start
wait_screen "work tree"
keys 1 g g T
wait_screen "Add a trailer to the message being written"
keys j Enter
wait_screen "Reviewed-by: Name <email>:"
screen | grep -q "who?" && fail "a list with nobody in it: $(screen)"
keys "Ann <ann@x>" Enter
wait_screen "added Reviewed-by: Ann <ann@x>"
[ "$(cat "$(git rev-parse --git-path CARVE_MESSAGE)")" = "
Reviewed-by: Ann <ann@x>" ] ||
	fail "draft: $(cat "$(git rev-parse --git-path CARVE_MESSAGE)")"
tui_quit
exit 0
