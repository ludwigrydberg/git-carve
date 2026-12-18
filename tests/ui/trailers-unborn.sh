#!/bin/sh
# SPDX-License-Identifier: MIT
# The trailer menu in a repository without commits: an empty history.
# With a name and email set it offers you, without them it asks for
# Name <email> at once, and Esc cancels that. Fixes offers no list of
# commits.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo
echo a >a.c
msg=$(git rev-parse --git-path CARVE_MESSAGE)

# you, as the only person
tui_start
wait_screen "work tree"
keys 1 g g T
wait_screen "Add a trailer to the message being written"
keys j Enter
wait_screen "T <t@t>"
screen | grep -q "bad revision" && fail "git log of HEAD: $(screen)"
keys Enter
wait_screen "added Reviewed-by: T <t@t>"
[ "$(cat "$msg")" = "
Reviewed-by: T <t@t>" ] || fail "draft: $(cat "$msg")"

# Fixes: no list of commits to offer, and Enter on nothing leaves it
keys T
wait_screen "Add a trailer to the message being written"
keys G k k k Enter
wait_screen "Fixes: a commit:"
screen | grep -q "choose from a list" && fail "a list offered: $(screen)"
keys Enter
wait_gone "Fixes: a commit"
screen | grep -q "which commit?" && fail "a list opened: $(screen)"
[ "$(cat "$msg")" = "
Reviewed-by: T <t@t>" ] || fail "draft changed: $(cat "$msg")"
tui_quit
rm -f "$msg"

# nobody: typing at once, and Esc leaves the draft as it was
TUI_ENV="GIT_COMMITTER_NAME= GIT_COMMITTER_EMAIL= EMAIL="
tui_start
wait_screen "work tree"
keys 1 g g T
wait_screen "Add a trailer to the message being written"
keys j Enter
wait_screen "Reviewed-by: Name <email>:"
keys Escape
wait_gone "Name <email>:"
[ ! -s "$msg" ] || fail "draft written: $(cat "$msg")"
tui_quit
exit 0
