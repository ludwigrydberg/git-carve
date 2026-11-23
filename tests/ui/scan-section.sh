#!/bin/sh
# SPDX-License-Identifier: MIT
# The cursor on a section row of the Files pane stays there when the scan
# of untracked files comes back, and Enter then still takes the section.
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

printf 'a\n' >a.c
printf 'a\n' >b.c
commit_all base
printf 'b\n' >a.c
printf 'b\n' >b.c
printf 'n\n' >new.c
# the full scan waits while $tmp/hold exists, as a slow one would
git_shim "case \" \$* \" in *\" --untracked-files=all \"*|*\" ls-files -z -o \"*)
	while [ -e '$tmp/hold' ]; do sleep 0.05; done ;;
esac"

touch "$tmp/hold"
tui_start
wait_screen "M a.c"
keys g g k
wait_active "Files"
wait_fcur 'Unstaged (2)' || fail "on the row: $(fcur)"
rm "$tmp/hold"
wait_gone "scanning untracked"
wait_idle
fcur | grep -q 'Unstaged (2)' || fail "the scan moved the cursor to: $(fcur)"
step_keys Enter
wait_screen "staged 2 files"
[ "$(git diff --cached --name-only | wc -l | tr -d ' ')" = 2 ] ||
	fail "staged: $(git diff --cached --name-only)"
tui_quit
exit 0
