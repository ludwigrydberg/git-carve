#!/bin/sh
# SPDX-License-Identifier: MIT
# The Series and Files column has one width whatever pane has the cursor:
# by the window and the subjects, at most two fifths of the window and so
# that the diff keeps 90 columns. Subjects longer than that are cut in the
# pane, and the status line carries the whole one. At 80 columns the panes
# stack and the Series pane is as wide as the screen. A resize down to
# too small and back gives the same width again.
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

echo a >a.c
commit_all "fdrv: retry the probe on -EAGAIN"
echo b >>a.c
commit_all "fdrv: fix a typo in the probe message"
echo c >>a.c
commit_all "fdrv: sleep instead of busy-waiting"

# the column of the frame between the lists and the diffs, on the row
# of the Files pane's title
divider() {
	screen | grep 'Files' | head -n 1 | awk '{ print index($0, "kl") }'
}

# same_width <width>: the divider does not move from pane to pane
same_width() {
	_w=$(divider)
	for _p in Series Files Commit Staged; do
		tui_focus "$_p"
		[ "$(divider)" = "$_w" ] ||
			fail "$1: the column moved in $_p: $(screen | head -n 8)"
	done
}

TUI_W=80 TUI_H=24 tui_start
wait_screen 'Commit HEAD'
screen | grep -q 'HEAD .*fdrv: sleep instead of busy-waiting' ||
	fail "80: cut although stacked: $(screen | head -n 5)"
tui_quit

# 100 and 120 columns keep 90 for the diff: the subjects are cut, also
# with the cursor in the Series pane, and whole on the status line
for TUI_W in 100 120; do
	export TUI_W
	TUI_H=24
	export TUI_H
	tui_start
	wait_screen 'Commit HEAD'
	inner | grep -q '^\* HEAD .*busy-waiting' &&
		fail "$TUI_W: not cut: $(screen | head -n 5)"
	wait_screen "\"fdrv: sleep instead of busy-waiting\""
	keys J
	wait_screen "\"fdrv: fix a typo in the probe message\""
	screen | tail -n 2 | grep -q "^ ~1 " ||
		fail "$TUI_W: status: $(screen | tail -n 2)"
	same_width "$TUI_W"
	tui_quit
done

# a wide window shows the subjects whole in every pane
TUI_W=200 TUI_H=30 tui_start
wait_screen 'Commit HEAD'
same_width 200
screen | grep -q 'HEAD  [0-9a-f]* fdrv: sleep instead of busy-waiting' ||
	fail "200: HEAD cut: $(screen | head -n 6)"
wide=$(divider)
# down to too small and back, the same width again
tui_resize 30 10
wait_screen "too small"
tui_resize 200 30
wait_gone "too small"
wait_screen 'Commit '
[ "$(divider)" = "$wide" ] ||
	fail "after the resize the column is at $(divider), was $wide"
tui_quit
