#!/bin/sh
# SPDX-License-Identifier: MIT
# Space on a line of a file renamed in the work tree is two steps, the
# move and git apply, in one transaction: when git apply fails, the move
# is not left staged, and the next Space stages the line.
. "$(dirname "$0")/../lib-tmux.sh"
new_repo
i=1
while [ $i -le 20 ]; do echo "line $i"; i=$((i + 1)); done >old.c
commit_all base
mv old.c new.c
echo "line 21" >>new.c
before=$(git ls-files -s | git hash-object --stdin)

tui_start
wait_screen "old.c -> new.c"
wait_gone "scanning untracked"
wait_screen "Unstaged: "
git_shim 'case " $* " in *" apply "*) exit 1 ;; esac'
tui_focus "Unstaged:"
keys G
keys Space
wait_screen "Can't"
[ "$(git ls-files -s | git hash-object --stdin)" = "$before" ] ||
	fail "the move left staged: $(git status --short)"
rm "$tmp/bin/git"
keys Escape
keys Space
wait_screen "Staged (1)"
[ "$(git show :new.c | tail -n 1)" = "line 21" ] || fail "line 21 not staged"
tui_quit
exit 0
