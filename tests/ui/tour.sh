#!/bin/sh
# SPDX-License-Identifier: MIT
# The sensor tour (tests/demo/sensor.sh) in the layout users get, at
# 80x24 and 120x40: move the guard a review asks for into "sensor: read
# temperature", leave the comment beside it, then undo the move. Before
# each key the screen must tell what it does: the focus and the way to
# the guard, what moves where with a way back, the question with its
# answer keys, and after it what happened and how to undo it. Declining
# and cancelling change nothing, a staging from elsewhere while the
# question is open makes the yes do nothing, the move gives the trees
# built here without git carve and leaves the comment alone unstaged,
# and one undo restores both commits and both additions.
# matrix: M19
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo
top=$tmp

# tour_row <subject>: whether the list on the screen has a row for it
tour_row() { screen | grep -q -E "[x|│][ >][0-9a-f]{7,} $1"; }
# tour_undo: the undo entries
tour_undo() { carve undo --list 2>&1; }
# tour_trees: the trees the move should give, sensor.c with the guard
# and without the comment in "sensor: read temperature" and the README of
# the docs commit above it, built in an index of their own
tour_trees() {
	grep -v -F "/* Convert tenths to degrees. */" sensor.c >"$top/guard.c"
	_blob=$(git hash-object -w "$top/guard.c")
	GIT_INDEX_FILE=$top/tour.index git read-tree HEAD~1
	GIT_INDEX_FILE=$top/tour.index git update-index \
		--cacheinfo "100644,$_blob,sensor.c"
	want1=$(GIT_INDEX_FILE=$top/tour.index git write-tree)
	GIT_INDEX_FILE=$top/tour.index git update-index \
		--cacheinfo "100644,$(git rev-parse HEAD:README),README"
	want0=$(GIT_INDEX_FILE=$top/tour.index git write-tree)
	rm -f "$top/tour.index"
}

# tour <cols> <rows>: the tour on a new fixture in a terminal that size
tour() {
	TUI_W=$1
	TUI_H=$2
	sh "$TESTS_DIR/demo/sensor.sh" "$top/sensor-$1"
	cd "$top/sensor-$1" || fail "no fixture"
	start=$(state)
	tour_trees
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
	wait_screen "Space: stage line  v: range  t: move  u: undo"
	wait_match '>  *5 +    if (raw < 0)' || fail "cursor not on the guard: $(screen)"

	# the list: one line, the commit that added the code around it,
	# the published base not offered, and the way back
	keys t
	wait_screen "Move 1 line of sensor.c into which commit?"
	wait_screen "Enter: choose"
	wait_screen "Esc: cancel"
	tour_row "docs: describe temperature units" || fail "no docs: $(screen)"
	screen | grep -q -E '[x|│]>[0-9a-f]{7,} sensor: read temperature' ||
		fail "not on sensor: read temperature: $(screen)"
	tour_row "sensor: add the header" && fail "the base offered: $(screen)"

	# the question alone, with its answer keys and why two ids change
	keys Enter
	wait_screen "y/N"
	# the whole question on one line or wrapped over two
	screen | tail -n 2 | tr -s ' \n' '  ' | grep -q -F \
		"Move 1 line of sensor.c into b8e7d03 \"sensor: read temperature\"? 2 commits get new ids [y/N]" ||
		fail "the question: $(screen | tail -n 3)"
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

	# a staging from elsewhere while the question is open: the yes does
	# nothing and says so, and the staging stays
	keys t
	wait_screen "which commit?"
	keys Enter
	wait_screen "y/N"
	echo other >other.c
	git add other.c
	staged=$(git write-tree)
	keys y
	wait_screen "the index changed while the question was open"
	[ "$(git rev-parse HEAD)" = 0119864fadb56408e3fae0d8be6a09bce3693c58 ] ||
		fail "moved after a staging from elsewhere"
	[ "$(git write-tree)" = "$staged" ] || fail "the staging from elsewhere went"
	[ "$(tour_undo)" = "$undo0" ] || fail "the refusal left an undo entry"
	keys Escape
	wait_gone "the index changed while the question was open"
	git rm -q --cached other.c
	rm other.c
	[ "$(state)" = "$start" ] || fail "not as at the start"

	# yes: the trees built above, the docs patch as it was, nothing
	# staged, the comment alone left, and the result names the undo key
	keys t
	wait_screen "which commit?"
	keys Enter
	wait_screen "y/N"
	keys y
	wait_screen 'moved 1 line of sensor.c into "sensor: read temperature"  u: undo'
	[ "$(git rev-parse HEAD~1^{tree})" = "$want1" ] ||
		fail "sensor: $(git show HEAD~1:sensor.c)"
	[ "$(git rev-parse HEAD^{tree})" = "$want0" ] || fail "the docs tree"
	[ "$(git rev-parse --short=7 HEAD~2)" = 63a64b6 ] || fail "the base changed"
	[ "$(git show --format= HEAD)" = "$docs" ] || fail "docs patch changed"
	[ -z "$(git diff --cached)" ] || fail "staged: $(git diff --cached)"
	[ "$(git diff | grep '^[-+]')" = "--- a/sensor.c
+++ b/sensor.c
+    /* Convert tenths to degrees. */" ] ||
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
