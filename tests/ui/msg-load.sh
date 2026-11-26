#!/bin/sh
# SPDX-License-Identifier: MIT
# The message of an action stays when the next file's diff is slow to
# load: the loading line takes its place only while it loads.
. "$(dirname "$0")/../lib-tmux.sh"
new_repo
printf 'a\n' >a.c
printf 'b\n' >b.c
commit_all base
printf 'a\nA\n' >a.c
# a diff of more than a megabyte, which tells its progress
awk 'BEGIN { for (i = 0; i < 40000; i++) printf "line %d of a big change, long enough\n", i }' >b.c

tui_start
wait_screen "Unstaged (2)"
wait_fcur 'a\.c' || fail "cursor: $(fcur)"
keys Enter
wait_screen "Staged (1)"
wait_fcur 'b\.c' || fail "cursor after Enter: $(fcur)"
# the diff of b.c loaded, and the message of the stage is still there
wait_screen "line 1 of a big change"
wait_gone "loading the diff of"
wait_screen "staged a.c"
tui_quit
exit 0
