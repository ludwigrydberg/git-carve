#!/bin/sh
# SPDX-License-Identifier: MIT
# u after c puts the message of the commit back in the Message pane, to
# commit with again (undo-commit-message.sh), its lines that start with #
# too.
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

# a subject and a body line that start with #, back and committed again
draft=$(git rev-parse --git-path CARVE_MESSAGE)
rm -f "$draft"
git reset -q
echo c >>a.c
carve stage-file a.c || fail "stage"
printf '#123 adjust timeout\n\nUse this value\n#define TIMEOUT 20\n' >"$tmp/hash"
carve commit -F "$tmp/hash" >/dev/null || fail "commit with #"
want=$(git log -1 --format=%B)
tree=$(git rev-parse HEAD^{tree})
tui_start
wait_screen "#123 adjust timeout"
keys u
wait_screen "undid commit"
keys k
wait_screen "Series: work tree"
# the draft's subject in the preview, no comment
wait_screen "#123 adjust timeout"
keys c
wait_screen "committed"
[ "$(git log -1 --format=%B)" = "$want" ] ||
	fail "# lines lost: $(git log -1 --format=%B)"
[ "$(git rev-parse HEAD^{tree})" = "$tree" ] || fail "another tree"
tui_quit
exit 0
