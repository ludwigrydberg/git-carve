#!/bin/sh
# SPDX-License-Identifier: MIT
# A whole commit dropped (gR) or moved (gp) from the Series pane. gp shows
# the Series pane alone with the commit moving through the series as it
# would be, each commit once: j and k swap it with its neighbours, gg and
# G take it to the ends, it stops at both, and the title says where it is.
# Its row has an arrow to its id, four columns to the right of the
# others. Enter asks about the order shown, back where it was it says
# nothing moved, and Esc gives up. The question then shows the series as
# it will be, Enter says yes and Esc no. The work tree row and marked
# commits are refused, u undoes, and a drop that stops on a conflict says
# so and X gives it up. At 80x24 as at 120x40, in UTF-8 too.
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

# rr_rows: the subjects of the Series pane top down, with > before the one
# moved
rr_rows() {
	inner | sed -n -E 's/^ -+> [0-9a-f]{7} ([A-Z]: [a-z]+).*/>\1/p
		s/^ (─)+▶ [0-9a-f]{7} ([A-Z]: [a-z]+).*/>\2/p
		s/^[ >*][ !+M](HEAD|~[0-9]+)? *[0-9a-f]{7} ([A-Z]: [a-z]+).*/\2/p' |
		tr '\n' '|'
}
# rr_col <subject>: the column of the id of the commit with that subject
rr_col() {
	inner | awk -v s="$1" 'NR > 2 && index($0, s) {
		match($0, /[0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f] /)
		print RSTART; exit }'
}
# rr_rows_are <rows>: until the pane shows them
rr_rows_are() {
	n=0
	while [ "$(rr_rows)" != "$1" ]; do
		[ $n -lt 50 ] || fail "rows $(rr_rows), not $1: $(screen)"
		sleep 0.1
		n=$((n + 1))
	done
}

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

	# gp on C: it stays where it is, its row with the arrow
	step_keys gg j
	keys gp
	wait_screen "Move commit  HEAD  1/3"
	wait_screen 'j/k Move   Enter Preview   Esc Cancel'
	wait_screen 'Enter: preview  Esc: cancel'
	rr_rows_are ">C: three|B: two|A: one|"
	# one j: B C A at once, the id of C four columns to the right
	keys j
	rr_rows_are "B: two|>C: three|A: one|"
	wait_screen "Move commit  2/3"
	[ "$(rr_col "C: three")" = $(($(rr_col "B: two") + 4)) ] ||
		fail "$size: C not four columns in: $(screen | head -n 6)"
	[ "$(rr_col "A: one")" = "$(rr_col "B: two")" ] ||
		fail "$size: A and B not in one column"
	# while placing gR and gp again do nothing, in no other order
	keys g R g p
	wait_idle
	screen | grep -q 'Drop' && fail "$size: gR asked while placing"
	rr_rows_are "B: two|>C: three|A: one|"
	# the bottom stops it, and the divider stays below
	keys j j
	rr_rows_are "B: two|A: one|>C: three|"
	wait_screen "Move commit  3/3"
	inner | grep -A1 'C: three' | tail -n 1 | grep -q -- '-- up --' ||
		fail "$size: the divider moved: $(screen | head -n 8)"
	keys Escape
	wait_screen 'nothing moved'
	[ "$(git rev-parse HEAD)" = "$tip" ] || fail "$size: Esc moved"
	# the layout as before, C without the arrow, its id in column 9
	[ "$(rr_col "C: three")" = 9 ] ||
		fail "$size: C stays indented after Esc: $(screen | head -n 6)"
	inner | grep -q -- '--->' && fail "$size: the arrow stays after Esc"

	# from B: up, down past where it was, the ends, the arrow keys, and
	# back where it was Enter moves nothing and leaves no undo entry
	step_keys gg j j
	undo=$(carve undo --list 2>&1)
	keys gp
	rr_rows_are "C: three|>B: two|A: one|"
	keys k
	rr_rows_are ">B: two|C: three|A: one|"
	wait_screen "Move commit  HEAD  1/3"
	keys k
	rr_rows_are ">B: two|C: three|A: one|"
	keys j j
	rr_rows_are "C: three|A: one|>B: two|"
	keys g g
	rr_rows_are ">B: two|C: three|A: one|"
	keys G
	rr_rows_are "C: three|A: one|>B: two|"
	keys Up
	rr_rows_are "C: three|>B: two|A: one|"
	keys Down Up
	rr_rows_are "C: three|>B: two|A: one|"
	keys Enter
	wait_screen 'nothing moved'
	[ "$(git rev-parse HEAD)" = "$tip" ] || fail "$size: back moved"
	[ "$(carve undo --list 2>&1)" = "$undo" ] ||
		fail "$size: an undo entry for nothing"

	# only y approves: Enter twice declines, sent together and one at a
	# time, as n N and Esc do, and other keys wait on and reach no pane
	step_keys gg j
	title=$(screen | sed -n 2p)
	keys gp j Enter Enter
	wait_screen 'nothing moved'
	wait_idle
	keys gp j Enter
	wait_match 'on top of [0-9a-f]* "A: one"?'
	wait_screen 'y Confirm    n / Esc / Enter Cancel'
	step_keys x j k G
	screen | grep -q 'y Confirm' || fail "$size: closed by another key"
	keys Enter
	wait_gone 'y Confirm'
	wait_screen 'nothing moved'
	for rr_no in n N Escape; do
		keys gp j Enter
		wait_screen 'y Confirm'
		keys "$rr_no"
		wait_gone 'y Confirm'
		wait_screen 'nothing moved'
	done
	wait_idle
	[ "$(screen | sed -n 2p)" = "$title" ] ||
		fail "$size: a key reached the pane: $(screen | sed -n 2p)"
	[ "$(git rev-parse HEAD)" = "$tip" ] || fail "$size: a no moved"
	[ "$(carve undo --list 2>&1)" = "$undo" ] ||
		fail "$size: an undo entry for a no"
	# Y moves, with one undo entry
	keys gp j Enter
	wait_screen 'y Confirm'
	keys Y
	wait_match 'moved [0-9a-f]* "C: three" on top of'
	[ "$(carve undo --list 2>&1 | grep -c move-commit)" = $(($(printf '%s\n' "$undo" | grep -c move-commit) + 1)) ] ||
		fail "$size: undo entries: $(carve undo --list 2>&1)"
	step_keys u
	wait_screen 'undid move-commit'
	[ "$(git rev-parse HEAD)" = "$tip" ] || fail "$size: undo the Y move"

	# C on top of A: the question shows the series as it will be
	step_keys gg j
	keys gp j Enter
	wait_match 'on top of [0-9a-f]* "A: one"? 2 commits get new ids'
	screen | grep -q -E '\* [0-9a-f]+ C: three' || fail "$size: preview: $(screen)"
	keys y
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
	keys y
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
keys y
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
	wait_screen 'y Confirm'
	screen | awk 'f && /Esc/ { exit } f { print } /series then:/ { f = 1 }' |
		grep -oE '[ *] [0-9a-f]{7} [A-Z]: [a-z]+' | cut -c11- | tr '\n' '|'
}

# the question shows the series the yes makes, for a move and a drop
git reset -q --hard "$tip"
tui_start
wait_screen 'Commit HEAD (1)'
tui_focus 'Series'
step_keys gg j
keys gp j Enter
wait_match '2 commits get new ids'
want=$(preview)
[ "$want" = "B: two|C: three|A: one|" ] || fail "move preview: $want $(screen)"
keys y
wait_match 'moved [0-9a-f]* "C: three"'
[ "$(series_subjects)" = "$want" ] || fail "moved: $(series_subjects) not $want"
step_keys gg j j
keys gR
wait_match 'Drop [0-9a-f]* "C: three"?'
want=$(preview)
[ "$want" = "B: two|A: one|" ] || fail "drop preview: $want"
keys y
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
# the only commit it can move among: j stays, Enter moves nothing
keys gp
wait_screen "Move commit  HEAD  1/1"
keys j Enter
wait_screen 'nothing moved'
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
keys y
wait_match 'dropped [0-9a-f]* "E: five"; 1 commit left empty went too'
[ "$(series_subjects)" = "B: two|A: one|" ] || fail "emptied: $(series_subjects)"
tui_quit

# UTF-8: the arrow of lines, and gp rebound, also from the list after g
git reset -q --hard "$tip"
git config carve.keys.move-commit gP
TUI_LOCALE=en_US.UTF-8 tui_start
wait_screen 'Commit HEAD (1)'
tui_focus 'Series'
step_keys gg j
keys gP j
rr_rows_are "B: two|>C: three|A: one|"
wait_screen "Series — Move commit  2/3"
inner | grep -q '^ ─────────▶ [0-9a-f]\{7\} C: three' ||
	fail "no arrow of lines: $(screen | head -n 6)"
keys Escape
wait_screen 'nothing moved'
keys g '?'
wait_screen "after g"
keys P
rr_rows_are ">C: three|B: two|A: one|"
keys j Enter
wait_match 'on top of [0-9a-f]* "A: one"'
keys y
wait_match 'moved [0-9a-f]* "C: three" on top of'
[ "$(series_subjects)" = "B: two|C: three|A: one|" ] ||
	fail "rebound: $(series_subjects)"
tui_quit
exit 0
