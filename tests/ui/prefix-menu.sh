#!/bin/sh
# SPDX-License-Identifier: MIT
# A prefix such as g waits for its second key with no time limit and
# draws no menu. A key typed on at once (in one write or two) runs its
# action once with nothing drawn, and after a wait only a hint on the
# message line says what can follow. Esc ends the sequence and nothing
# else, the marks stay. ? after the prefix opens a list of the keys that
# follow it in the pane in focus. It moves with j, k and the arrows, runs
# a row by Enter or by its last key, ignores other keys, and Esc and q
# close it. A resize keeps its cursor. A rewrite it starts asks first and
# a no changes nothing. The terminal output shows that a typed sequence
# draws neither the hint nor the list. The same at 80x24 and 120x40, then
# in a small terminal and with the keys rebound (another prefix, aliases,
# none, a bound g?, a suffix the list takes for itself).
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo
# written for all files shown at the start, no longer the default
git config carve.allFiles true

printf 'a\nb\nc\n' >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
echo d >>a.c
git commit -q -a -m "drv: one"
printf 'e\nf\ng\nh\ni\n' >>a.c
echo f >b.c
git add b.c
echo g >>b.c
git config carve.keys.all-files gF

# pm_start: the TUI, with what it writes to the terminal in $tmp/stream
pm_start() {
	: >"$tmp/stream"
	tui_start
	wait_screen "Series"
	tmux -L "$TMUX_SOCK" pipe-pane -t t -o "cat >>'$tmp/stream'" ||
		fail "tmux pipe-pane"
	wait_idle
}
# pm_never <text>: the TUI never wrote text to the terminal
pm_never() {
	grep -q -F "$1" "$tmp/stream" && fail "drew '$1'"
	return 0
}
# pm_row <row>: the row of the list with the cursor
pm_row() {
	screen | grep -q -F "x>$1" || fail "the cursor is not on $1: $(screen)"
}
# pm_has <row>: a row of the list
pm_has() {
	screen | grep -q -F "$1" || fail "no row $1: $(screen)"
}
# pm_lacks <key>: no row of the list for it
pm_lacks() {
	screen | grep -q -E "x[ >]$1  " && fail "$1 listed: $(screen)"
	return 0
}
# pm_view: the screen without the message line, which holds the hint
pm_view() {
	screen | sed '$d'
}
# pm_staged: the changed lines in the index
pm_staged() {
	git diff --cached --numstat | awk '{ n += $1 + $2 } END { print n + 0 }'
}
# pm_state: HEAD, the index, the work tree and the undo entries
pm_state() {
	git rev-parse HEAD
	git write-tree
	git diff
	carve undo --list 2>&1
}
# pm_all <on|off>: gF in the diff has turned all files on or off once
pm_all() {
	if [ "$1" = on ]; then
		wait_screen "all files: moving"
	else
		wait_screen "one file at a time"
	fi
}

for size in 80x24 120x40; do
	TUI_W=${size%x*}
	TUI_H=${size#*x}
	pm_start
	keys 3
	wait_idle

	# typed on in one write: it runs once and nothing is drawn
	step_keys g F
	pm_all off
	pm_never "Choose an action"
	pm_never "after g"
	# two keys at once and after a wait: the same, the wait shows the hint
	keys g
	keys F
	pm_all on
	keys g
	wait_screen "g...  Choose an action   ? Show commands   Esc Cancel"
	keys F
	pm_all off
	wait_gone "Choose an action"
	pm_never "after g"

	# Esc ends the sequence only: the view stays as it was and Space then
	# stages the five lines marked
	staged=$(pm_staged)
	step_keys Home ')'
	keys m m m m m
	wait_idle
	before=$(pm_view)
	keys g
	wait_screen "Choose an action"
	keys Escape
	wait_gone "Choose an action"
	wait_idle
	[ "$(pm_view)" = "$before" ] || fail "g Esc changed the screen: $(screen)"
	step_keys Space
	[ "$(pm_staged)" = $((staged + 5)) ] ||
		fail "g Esc lost marks: $(git diff --cached --numstat)"
	step_keys u
	[ "$(pm_staged)" = "$staged" ] || fail "u kept the lines staged"
	# a later Esc clears the marks as always: Space stages one line, not
	# the two marked, and j moves
	step_keys Home ')'
	keys m m
	wait_idle
	keys Escape
	step_keys Space
	[ "$(pm_staged)" = $((staged + 1)) ] ||
		fail "Esc kept the marks: $(git diff --cached --numstat)"
	step_keys u
	keys g
	wait_screen "Choose an action"
	keys Escape
	wait_gone "Choose an action"
	before=$(pm_view)
	keys j
	wait_idle
	[ "$(pm_view)" != "$before" ] || fail "j after g Esc did nothing"

	# ? opens the list of the diff, the first row chosen
	keys g '?'
	wait_screen "Keys in the diff after g"
	pm_row "g/  list every search hit"
	pm_has "ga  move every change"
	pm_has "gF  one file at a time, or the diffs of all files"
	pm_has "gm  mark a changed line and its pair"
	pm_lacks gs
	pm_lacks gD
	# by letter, lower case first
	[ "$(screen | sed -n 's/^.*x[ >]\(g.\)  .*/\1/p' | tr '\n' ' ')" = \
		"g/ ga gd gF gg gl gm gT " ] || fail "order: $(screen)"
	keys j
	pm_row "ga  "
	keys Down
	pm_row "gd  "
	keys k
	pm_row "ga  "
	keys Up
	pm_row "g/  "
	# another key leaves it open and does nothing
	keys x
	wait_idle
	pm_row "g/  "
	# Enter runs the row once
	keys j j j Enter
	wait_gone "Keys in the diff after g"
	pm_all on
	# its last key runs a row
	keys g '?'
	wait_screen "Keys in the diff after g"
	keys F
	wait_gone "Keys in the diff after g"
	pm_all off
	# Esc and q close it, and nothing runs
	for k in Escape q; do
		keys g '?'
		wait_screen "Keys in the diff after g"
		keys $k
		wait_gone "Keys in the diff after g"
	done
	wait_idle
	screen | grep -q "all files: moving" && fail "a close ran gF"

	# a resize while it is open keeps the row chosen
	keys g '?'
	wait_screen "Keys in the diff after g"
	keys j j j
	pm_row "gF  "
	tui_resize 100 30
	wait_screen "Keys in the diff after g"
	pm_row "gF  "
	keys Escape
	wait_gone "Keys in the diff after g"
	tui_resize "$TUI_W" "$TUI_H"

	# z in the diff: the scroll keys, Z without its finish: no ?
	keys z '?'
	wait_screen "Keys in the diff after z"
	pm_has "zb  the cursor line to the bottom"
	pm_has "zt  the cursor line to the top"
	pm_has "zz  the cursor line to the middle"
	keys Escape
	wait_gone "after z"
	keys Z
	wait_screen "Z...  Choose an action   Esc Cancel"
	keys Escape
	wait_gone "Choose an action"

	# a rewrite from the list asks first, and no leaves everything
	keys 1 j
	wait_screen "> HEAD  "
	state=$(pm_state)
	keys g '?'
	wait_screen "Keys in the Series pane after g"
	pm_has "gR  drop the commit from the series"
	pm_lacks gm
	keys R
	wait_screen "y Confirm    n / Esc / Enter Cancel"
	keys Escape
	wait_gone "y Confirm"
	wait_idle
	[ "$(pm_state)" = "$state" ] || fail "a no to gR changed: $(pm_state)"
	# the same as typed
	keys g R
	wait_screen "y Confirm    n / Esc / Enter Cancel"
	keys Escape
	wait_gone "y Confirm"
	wait_idle
	[ "$(pm_state)" = "$state" ] || fail "a no to gR changed: $(pm_state)"
	tui_quit
done

# small: the short hint, and the list scrolls to its cursor
TUI_W=80 TUI_H=24
pm_start
tui_resize 40 12
wait_gone "Files"
keys 3
wait_idle
keys g
wait_screen "g...  ? commands   Esc cancel"
keys '?'
wait_screen "after g"
keys j j j j j j
pm_row "gm  "
keys Enter
wait_gone "after g"
tui_quit

# a UTF-8 terminal: the ellipsis
TUI_LOCALE=en_US.UTF-8 TUI_W=80 TUI_H=24
pm_start
keys g
wait_screen "g… "
keys Escape
tui_quit
TUI_LOCALE=

# rebound: three commands under a comma, aliases with one the list moves
# with, a key unbound, the finish gone and with it Z
git config carve.keys.absorb ',a'
git config carve.keys.squash-into ',s'
git config carve.keys.trailers ',t'
git config carve.keys.all-files 'gF gX gj'
git config carve.keys.signoff-series none
git config carve.keys.finish none
TUI_W=120 TUI_H=40
pm_start
keys ',' '?'
wait_screen "Keys in the Series pane after ,"
pm_lacks ",a"
pm_has ",s  squash commits into an older one"
pm_has ",t  add a trailer"
keys Escape
wait_gone "after ,"
keys g '?'
wait_screen "Keys in the Series pane after g"
pm_lacks ga
pm_lacks gs
pm_lacks gT
pm_lacks gt
keys Escape
wait_gone "after g"
keys ','
wait_screen ",...  Choose an action"
keys Escape
wait_gone "Choose an action"
# no Z sequence left: Z is no prefix
keys Z
wait_idle
screen | grep -q "Z\.\.\." && fail "Z is still a prefix: $(screen)"
keys 3
wait_idle
keys ',' '?'
wait_screen "Keys in the diff after ,"
pm_has ",a  "
pm_has ",t  "
pm_lacks ",s"
keys Escape
wait_gone "after ,"
# every alias runs, gj too, while j in the list moves
step_keys g X
pm_all off
step_keys g j
pm_all on
keys g '?'
wait_screen "Keys in the diff after g"
pm_has "gj  one file at a time"
pm_has "gX  one file at a time"
keys j
wait_idle
screen | tail -n 1 | grep -q "one file at a time" &&
	fail "j in the list ran gj"
while ! screen | grep -q -F "x>gj  "; do
	keys j
	wait_idle
done
keys Enter
wait_gone "after g"
pm_all off
tui_quit

# g? bound to an action: it runs, and the hint offers no list
git config carve.keys.message-pane 'g?'
pm_start
keys g
wait_screen "g...  Choose an action   Esc Cancel"
keys '?'
wait_screen "message pane"
pm_never "after g"
tui_quit
exit 0
