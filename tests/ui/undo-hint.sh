#!/bin/sh
# SPDX-License-Identifier: MIT
# After an operation that undo takes back, its result names the key: a
# move, as bound (U here). Undo says what it took back in the move's
# words. A question declined, a refusal and a move
# stopped on a conflict, where undo waits for its end, name none.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

printf '1\n2\n3\n4\n5\n6\n' >a.c
echo x >b.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
printf '1\nTWO\n3\n4\n5\n6\n' >a.c
commit_all "drv: two"
printf '1\nTWO\n3\n4\n5\nSIX\n' >a.c
echo X >b.c
commit_all "drv: x"
printf '1\nTWO\n3\nFOUR\n5\nSIX\n' >a.c

git config carve.keys.undo U
tui_start
wait_screen "Series"
keys 3
wait_active "Diff (unstaged): a.c"
# n to the question: no entry, no hint
keys : n 4 Enter t
wait_screen "Move 1 line of a.c into which commit?"
keys j Enter
wait_screen 'new ids'
keys n
wait_screen "nothing rewritten"
screen | tail -n 1 | grep -q 'U: undo' && fail "declined: $(screen | tail -n 1)"
# yes: the result and the key
keys : n 4 Enter t
wait_screen "Move 1 line of a.c into which commit?"
keys j Enter
wait_screen 'new ids'
keys y
wait_screen 'moved 1 line of a.c into "drv: two"  U: undo'
keys U
wait_screen 'undid the move of 1 line of a.c into "drv: two"'
screen | tail -n 1 | grep -q 'U: undo' && fail "undo: $(screen | tail -n 1)"

# a change of SIX into drv: two, which has 6 there: stopped, no hint
printf '1\nTWO\n3\n4\n5\nSEVEN\n' >a.c
keys C-l
wait_screen "Unstaged (1)"
keys 3
wait_active "Diff (unstaged): a.c"
keys : n 6 Enter t
wait_screen "Move 1 line of a.c into which commit?"
keys j Enter
wait_screen 'new ids'
keys y
wait_screen "key: close"
screen | grep -q 'U: undo' && fail "stopped: $(screen)"
keys Escape
wait_gone "key: close"
screen | grep -q 'U: undo' && fail "stopped: $(screen | tail -n 2)"
keys X
wait_screen "y Confirm"
keys y
wait_gone "X: abort"
tui_quit
exit 0
