#!/bin/sh
# SPDX-License-Identifier: MIT
# u after c puts the message of the commit back in the Message pane, to
# commit with again (undo-commit-message.sh).
CARVE_TEST_LAYOUT=default
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

echo a >a.c
commit_all base
echo b >>a.c
git add a.c
printf 'drv: from the pane\n\nWhy it changes.\n' \
	>"$(git rev-parse --git-path CARVE_MESSAGE)"

tui_start
wait_screen "drv: from the pane"
keys c
wait_screen "committed"
[ "$(git log -1 --format=%s)" = "drv: from the pane" ] ||
	fail "not committed: $(git log -1 --format=%s)"
wait_screen "No message yet"
keys u
wait_screen "undid commit"
[ "$(git log -1 --format=%s)" = base ] || fail "not undone"
wait_screen "drv: from the pane"
tui_quit
exit 0
