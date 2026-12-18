#!/bin/sh
# SPDX-License-Identifier: MIT
# The question before a sign-off names only the commits that get it: with
# the oldest of five marked commits signed off already it asks about the
# other four, and four get new ids. The oldest keeps its id. With every
# commit signed off there is no question and no undo entry.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

echo base >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
for n in 1 2 3 4 5; do
	echo "$n" >>a.c
	if [ $n = 1 ]; then
		git commit -q -a -s -m "drv: commit $n"
	else
		git commit -q -a -m "drv: commit $n"
	fi
done
oldest=$(git rev-parse HEAD~4)

for size in 80x24 120x40; do
	TUI_W=${size%x*}
	TUI_H=${size#*x}
	tui_start
	wait_screen "Series: HEAD"
	keys m m m m m g t
	wait_screen "Add your Signed-off-by to 4 commits? 4 commits get new ids"
	screen | grep -q -F "* $(git rev-parse --short=7 HEAD~1) drv: commit 4" ||
		fail "no row of ~1: $(screen)"
	# a row of the question, not of the Series pane
	screen | grep -q "x [* ] $(git rev-parse --short=7 HEAD~4) drv" &&
		fail "the signed one named: $(screen)"
	keys Escape
	wait_screen "nothing rewritten"
	tui_quit
done

TUI_W=80 TUI_H=24
tui_start
wait_screen "Series: HEAD"
keys m m m m m g t
wait_screen "4 commits get new ids"
keys Enter
wait_screen "signed off 4 commits"
assert_eq "$(git rev-parse HEAD~4)" "$oldest"
for c in HEAD HEAD~1 HEAD~2 HEAD~3 HEAD~4; do
	[ "$(git log -1 --format=%B "$c" | grep -c '^Signed-off-by: T <t@t>$')" = 1 ] ||
		fail "$c: $(git log -1 --format=%B "$c")"
done
tui_quit

# all signed off: said without a question, nothing to undo
tip=$(git rev-parse HEAD)
undo=$(carve undo --list 2>&1)
tui_start
wait_screen "Series: HEAD"
keys m m m g t
wait_screen "they are signed off"
screen | grep -q -F "Enter: yes" && fail "asked: $(screen)"
tui_quit
assert_eq "$(git rev-parse HEAD)" "$tip"
assert_eq "$(carve undo --list 2>&1)" "$undo"
exit 0
