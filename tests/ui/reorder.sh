#!/bin/sh
# SPDX-License-Identifier: MIT
# A whole commit dropped (gR) or moved (gp) from the Series pane. gp shows
# the Series pane alone with a marker where the commit goes, moved with
# j and k, Enter places it and Esc gives up. The question then shows the
# series as it will be, Enter says yes and Esc no. The work tree row and
# marked commits are refused, u undoes, and a drop that stops on a
# conflict says so and X gives it up. At 80x24 as at 120x40.
# matrix: M39 M40
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

i=1
while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
edit "l 10" "l 10 A"
commit_all "A: one"
edit "l 20" "l 20 B"
commit_all "B: two"
edit "l 30" "l 30 C"
commit_all "C: three"
tip=$(git rev-parse HEAD)

for size in 80x24 120x40; do
	git reset -q --hard "$tip"
	TUI_W=${size%x*} TUI_H=${size#*x} tui_start
	wait_screen 'Commit HEAD (1)'
	tui_focus 'Series'

	# the work tree row and marks are refused
	echo x >>a.c
	step_keys F5 gg
	wait_inner '^>  work tree'
	keys gR
	wait_screen 'the work tree is no commit'
	git checkout -q -- a.c
	step_keys F5 gg j m
	keys gR
	wait_screen '1 commit marked: drop-commit takes one commit'
	# the box closes, then Esc clears the marks
	step_keys Escape Escape
	wait_screen 'marks cleared'

	# gp: the marker where the commit is, then lower, Esc gives up
	step_keys gg j
	keys gp
	wait_screen "is here"
	wait_screen 'Enter: place  Esc: cancel'
	inner | grep -q -E '^\* HEAD +[0-9a-f]+ C: three' ||
		fail "$size: the moved commit not marked: $(screen | head -n 9)"
	keys j j
	wait_match 'Move [0-9a-f]* here'
	inner | grep -E -A1 '^> .*Move [0-9a-f]+ here' | tail -n 1 |
		grep -q 'A: one' || fail "$size: marker not above A: $(screen)"
	keys Escape
	wait_screen 'nothing moved'
	[ "$(git rev-parse HEAD)" = "$tip" ] || fail "$size: Esc moved"

	# C on top of A: the question shows the series as it will be
	keys gp j j Enter
	wait_match 'on top of [0-9a-f]* "A: one"? 2 commits get new ids'
	screen | grep -q -E '\* [0-9a-f]+ C: three' || fail "$size: preview: $(screen)"
	keys Enter
	wait_match 'moved [0-9a-f]* "C: three" on top of'
	[ "$(series_subjects)" = "B: two|C: three|A: one|" ] ||
		fail "$size: moved: $(series_subjects)"
	step_keys u
	wait_screen 'undid move-commit'
	[ "$(git rev-parse HEAD)" = "$tip" ] || fail "$size: undo the move"

	# gR on B: the question, Esc keeps it, Enter drops it, u brings it back
	tui_focus 'Series'
	step_keys gg j j
	keys gR
	wait_match 'Drop [0-9a-f]* "B: two"? 1 commit gets a new id'
	keys Escape
	wait_screen 'not dropped'
	keys gR
	wait_match 'Drop [0-9a-f]* "B: two"?'
	keys Enter
	wait_match 'dropped [0-9a-f]* "B: two"'
	[ "$(series_subjects)" = "C: three|A: one|" ] ||
		fail "$size: dropped: $(series_subjects)"
	grep -q 'l 20 B' a.c && fail "$size: B's line stays"
	step_keys u
	wait_screen 'undid drop-commit'
	[ "$(git rev-parse HEAD)" = "$tip" ] || fail "$size: undo the drop"
	grep -q 'l 20 B' a.c || fail "$size: undo: B's line"
	tui_quit
done

# a drop that a later commit needs stops, and X gives it up
edit "l 20 B" "l 20 BB"
commit_all "D: four"
top=$(git rev-parse HEAD)
tui_start
wait_screen 'Commit HEAD (1)'
tui_focus 'Series'
step_keys gg j j j
keys gR
wait_match 'Drop [0-9a-f]* "B: two"?'
keys Enter
wait_screen 'the drop stopped with 1 conflicted file'
wait_match 'DROP [0-9a-f]* "B: two"'
# the box with the stop closes first
step_keys Escape
keys X
wait_screen 'Abort and restore the series as it was?'
keys y
wait_screen 'aborted'
[ "$(git rev-parse HEAD)" = "$top" ] || fail "X: not as before"
tui_quit

# preview: the subjects the open question shows newest first, without
# the dropped one
preview() {
	screen | awk 'f && /Esc/ { exit } f { print } /series then:/ { f = 1 }' |
		grep -oE '[ *] [0-9a-f]{7} [A-Z]: [a-z]+' | cut -c11- | tr '\n' '|'
}

# the question shows the series the yes makes, for a move and a drop
git reset -q --hard "$tip"
tui_start
wait_screen 'Commit HEAD (1)'
tui_focus 'Series'
step_keys gg j
keys gp j j Enter
wait_match '2 commits get new ids'
want=$(preview)
[ "$want" = "B: two|C: three|A: one|" ] || fail "move preview: $want"
keys Enter
wait_match 'moved [0-9a-f]* "C: three"'
[ "$(series_subjects)" = "$want" ] || fail "moved: $(series_subjects) not $want"
step_keys gg j j
keys gR
wait_match 'Drop [0-9a-f]* "C: three"?'
want=$(preview)
[ "$want" = "B: two|A: one|" ] || fail "drop preview: $want"
keys Enter
wait_match 'dropped [0-9a-f]* "C: three"'
[ "$(series_subjects)" = "$want" ] || fail "dropped: $(series_subjects) not $want"

# a published commit is neither dropped nor a place to move to
git tag pub HEAD~1
step_keys F5 gg j j j
keys gR
wait_screen 'is published (pub): git carve does not rewrite it'
step_keys Escape
here=$(git rev-parse HEAD)
step_keys gg j
keys gp j j j Enter
wait_screen 'is there already'
[ "$(git rev-parse HEAD)" = "$here" ] || fail "published history rewritten"
git tag -d pub >/dev/null
tui_quit

# a drop that leaves a later commit empty names it, and it goes too
edit "l 5" "l 5 E"
commit_all "E: five"
edit "l 5 E" "l 5"
commit_all "F: six"
f=$(git rev-parse --short=7 HEAD)
tui_start
wait_screen 'Commit HEAD (1)'
tui_focus 'Series'
step_keys gg j j
keys gR
if git_can merge-tree-stream; then
	wait_match 'Drop [0-9a-f]* "E: five"? No commit gets a new id'
	wait_screen 'is left empty and goes too'
	screen | grep -q -- "- $f F: six" || fail "the empty one not marked: $(screen)"
	# only B stays of what the preview shows, the commit E and F sit on
	want=$(preview)
	[ "$want" = "B: two|" ] || fail "empty preview: $want"
else
	# only the rebase can tell
	wait_match 'Drop [0-9a-f]* "E: five"? 1 commit gets a new id'
	wait_screen 'may be left empty and go too'
fi
keys Enter
wait_match 'dropped [0-9a-f]* "E: five"; 1 commit left empty went too'
[ "$(series_subjects)" = "B: two|A: one|" ] || fail "emptied: $(series_subjects)"
tui_quit
exit 0
