#!/bin/sh
# SPDX-License-Identifier: MIT
# git carve starts in Series with a diff shown: the unstaged changes of
# the work tree, else its staged ones, else HEAD with its message.
# Untracked files do not count. Tab goes Series, Message, the diffs and
# Files, Shift-Tab back, and a refresh keeps the pane and the row.
. "$(dirname "$0")/../lib-tmux.sh"
# as it starts for users, not in the layout of the other tests
CARVE_TEST_LAYOUT=default
new_repo

printf 'a 1\na 2\n' >a.c
printf 'b 1\n' >b.c
commit_all base
printf 'a 1\na 2 HEAD\n' >a.c
commit_all "drv: head"

# a clean tree (an untracked file does not count): HEAD and its message
echo u >u.t
tui_start
wait_active "Series"
wait_screen "Commit HEAD: a.c"
wait_screen "+a 2 HEAD"
wait_screen "drv: head"
# the order, declared here once
for p in Message "Commit HEAD" Files Series; do
	keys Tab
	wait_active "$p"
done
for p in Files "Commit HEAD" Message Series; do
	keys BTab
	wait_active "$p"
done
keys C-l
wait_active "Series"
wait_screen "Commit HEAD: a.c"
tui_quit

# only staged changes: the work tree with the staged diff
printf 'b 1 S\n' >b.c
git add b.c
tui_start
wait_active "Series"
wait_screen "Diff (staged): b.c"
wait_screen "+b 1 S"
tui_quit

# unstaged changes too: the unstaged diff, the Files cursor on it
printf 'a 1 U\na 2 HEAD\n' >a.c
tui_start
wait_active "Series"
wait_screen "Diff (unstaged): a.c"
wait_screen "+a 1 U"
screen | grep -q ">M a.c" || fail "the Files cursor is not on a.c: $(screen)"
tui_quit
exit 0
