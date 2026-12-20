#!/bin/sh
# SPDX-License-Identifier: MIT
# The commits t offers: the series only, as the Series pane shows it
# above its divider, not the published commits below it. With every
# commit published a message says so instead of an empty choice. F5
# reads the published end again.
# matrix: M23
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

printf 'a\n' >a.c
commit_all "drv: base"
git tag v0
printf 'a\nb\n' >a.c
commit_all "drv: one"
printf 'a\nb\nc\n' >a.c
commit_all "drv: two"
printf 'A\nb\nc\n' >a.c

tui_start
wait_screen "M a.c"
tui_focus "Files"
keys t
wait_screen "Move all changes of a.c into which commit?"
# a row of the list is "> abc1234 subject" or "  abc1234 subject"
row() { screen | grep -q -E "[x|│][ >][0-9a-f]{7,} $1"; }
row "drv: two" || fail "no drv: two: $(screen)"
row "drv: one" || fail "no drv: one: $(screen)"
row "drv: base" && fail "the published base offered: $(screen)"
keys Escape
wait_gone "which commit?"

# all published, which F5 reads again: no list, a message
git tag v1
keys F5
wait_screen "-- v1 --"
keys t
wait_screen "no commit to move into: all of HEAD's history is published"
# the box says what could not be done in the words of the key
wait_screen "Can't move"
screen | grep -q "which commit?" && fail "a list opened: $(screen)"
tui_quit
exit 0
