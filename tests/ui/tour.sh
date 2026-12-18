#!/bin/sh
# SPDX-License-Identifier: MIT
# The sensor tour (tests/demo/sensor.sh) in the layout users get, at
# 80x24 and 120x40: move the guard a review asks for into "sensor: read
# temperature", leave the comment beside it, then undo the move. Before
# each key the screen must tell what it does: the focus and the way to
# the guard, what moves where with a way back, the question with its
# answer keys, and after it what happened and how to undo it. Declining
# and cancelling change nothing, and one undo restores both commits and
# both additions.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo
top=$tmp

# tour_row <subject>: whether the list on the screen has a row for it
tour_row() { screen | grep -q -E "[x|│][ >][0-9a-f]{7,} $1"; }
# tour_undo: the undo entries
tour_undo() { carve undo --list 2>&1; }

# tour <cols> <rows>: the tour on a new fixture in a terminal that size
tour() {
	TUI_W=$1
	TUI_H=$2
	sh "$TESTS_DIR/demo/sensor.sh" "$top/sensor-$1"
	cd "$top/sensor-$1" || fail "no fixture"
	start=$(state)
	docs=$(git show --format= HEAD)
	undo0=$(tour_undo)

	# the start: Series in focus on the dirty work tree, both additions
	# shown, the key to the diff named
	tui_start
	wait_screen "Series: work tree"
	wait_screen "+    if (raw < 0) return -1;"
	wait_screen "+    /* Convert tenths to degrees. */"
	wait_screen " 3: select lines  4: files"

	# the diff, the cursor on the guard
	keys 3
	wait_screen "Space: stage line"
	wait_match '>  *5 +    if (raw < 0)' || fail "cursor not on the guard: $(screen)"

	# the list: one line, the commit that added the code around it,
	# the published base not offered, and the way back
	keys t
	wait_screen "Move 1 line of sensor.c into which commit?"
	wait_screen "Esc: cancel"
	tour_row "docs: describe temperature units" || fail "no docs: $(screen)"
	screen | grep -q -E '[x|│]>[0-9a-f]{7,} sensor: read temperature' ||
		fail "not on sensor: read temperature: $(screen)"
	tour_row "sensor: add the header" && fail "the base offered: $(screen)"

	# the question alone, with its answer keys and why two ids change
	keys Enter
	wait_screen "2 commits get"
	wait_screen "y/N"
	screen | grep -q "which commit?" && fail "list under the question: $(screen)"
	# no: nothing changed, the cursor where it was
	keys n
	wait_screen "nothing rewritten"
	[ "$(state)" = "$start" ] || fail "no changed something"
	[ "$(tour_undo)" = "$undo0" ] || fail "no left an undo entry"
	wait_match '>  *5 +    if (raw < 0)' || fail "the cursor moved: $(screen)"
	# reopened and cancelled: the same
	keys t
	wait_screen "which commit?"
	keys Escape
	wait_gone "which commit?"
	[ "$(state)" = "$start" ] || fail "Esc changed something"
	# from the work tree row in Series: the whole file, the same commits
	keys 1 t
	wait_screen "Move all changes of sensor.c into which commit?"
	tour_row "sensor: add the header" && fail "the base offered: $(screen)"
	keys Escape
	wait_gone "which commit?"
	[ "$(state)" = "$start" ] || fail "Esc in Series changed something"
	keys 3
	wait_match '>  *5 +    if (raw < 0)' || fail "the cursor moved: $(screen)"

	# yes: the guard in the earlier commit, the docs patch as it was,
	# the comment left, and the result names the undo key
	keys t
	wait_screen "which commit?"
	keys Enter
	wait_screen "y/N"
	keys y
	wait_screen 'moved 1 line of sensor.c into "sensor: read temperature"  u: undo'
	git show HEAD~1:sensor.c | grep -q 'if (raw < 0)' ||
		fail "no guard in sensor: $(git show HEAD~1:sensor.c)"
	git show HEAD~1:sensor.c | grep -q 'Convert' && fail "comment moved"
	[ "$(git show --format= HEAD)" = "$docs" ] || fail "docs patch changed"
	[ "$(git diff | grep '^[-+] ')" = "+    /* Convert tenths to degrees. */" ] ||
		fail "left in the work tree: $(git diff)"

	# one undo: both commits and both additions back
	keys u
	wait_screen "undid the move of 1 line of sensor.c"
	[ "$(state)" = "$start" ] || fail "undo did not restore all"
	tui_quit
	cd "$top" || fail "no top"
}

tour 80 24
tour 120 40
exit 0
