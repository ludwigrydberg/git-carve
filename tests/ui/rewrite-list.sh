#!/bin/sh
# SPDX-License-Identifier: MIT
# A rewrite of more marked commits than the question names asks over a
# list of every commit that gets a new id, newest first: those chosen
# marked with *, the others "(only a new id)". The list scrolls, so its
# last row can be read before the answer. Esc declines and Enter says
# yes. The same at 80x24 and 120x40, and scrolled at 80x12.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

echo base >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
for n in 1 2 3 4 5; do
	echo "$n" >>a.c
	git commit -q -a -m "drv: commit $n"
done
tip=$(git rev-parse HEAD)
seven() {
	git rev-parse --short=7 "$1"
}

# list_row <mark> <commit> <subject> [<note>]: a row of the list
list_row() {
	screen | grep -q -F -- "$1 $(seven "$2") $3$4" ||
		fail "no row $1 $2 $3$4: $(screen | tail -n 14)"
}

for size in 80x24 120x40; do
	TUI_W=${size%x*}
	TUI_H=${size#*x}
	tui_start
	wait_screen "Series: HEAD"
	# HEAD, ~1, ~3 and ~4 marked, ~2 not
	keys m m j m m g t
	wait_screen "Add your Signed-off-by to 4 commits? 5 commits get new ids"
	list_row "*" HEAD "drv: commit 5"
	list_row "*" HEAD~1 "drv: commit 4"
	list_row " " HEAD~2 "drv: commit 3" "  (only a new id)"
	list_row "*" HEAD~3 "drv: commit 2"
	list_row "*" HEAD~4 "drv: commit 1"
	wait_screen "y Confirm    n / Esc / Enter Cancel"
	keys Escape
	wait_screen "nothing rewritten"
	assert_eq "$(git rev-parse HEAD)" "$tip"
	tui_quit
done

# short: the last row seen by scrolling, then yes
TUI_W=80 TUI_H=24
tui_start
wait_screen "Series: HEAD"
tui_resize 80 12
wait_idle
keys m m j m m g t
wait_screen "5 commits get new ids"
wait_screen "y Confirm"
wait_match ' [0-9]+-[0-9]+ of [0-9]+ '
screen | grep -q -F "drv: commit 1" && fail "all rows at 80x12: $(screen)"
keys j j j j j
wait_screen "drv: commit 1"
keys y
wait_screen "signed off 4 commits"
for c in HEAD HEAD~1 HEAD~3 HEAD~4; do
	git log -1 --format=%B "$c" | grep -q '^Signed-off-by: T <t@t>$' ||
		fail "$c not signed: $(git log -1 --format=%B "$c")"
done
git log -1 --format=%B HEAD~2 | grep -q 'Signed-off-by' && fail "~2 signed"
tui_quit
