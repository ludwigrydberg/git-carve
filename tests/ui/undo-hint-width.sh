#!/bin/sh
# SPDX-License-Identifier: MIT
# The undo hint after an action stays whole at the end of the last line:
# a message too long for the line is cut before it, with a mark. At
# 80x24 and 120x40.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

long=drivers/net/ethernet/a-vendor/a-very-long-driver-name/with-a-subdirectory/and-a-long-file-name.c
mkdir -p "${long%/*}"
echo a >"$long"
commit_all base
echo b >>"$long"

for size in 80x24 120x40; do
	TUI_W=${size%x*}
	TUI_H=${size#*x}
	tui_start
	keys 4
	wait_screen "and-a-long-file-name.c"
	keys Enter
	wait_screen "Staged (1)"
	screen | tail -n 1 | grep -q -E "u: undo *$" ||
		fail "$size: $(screen)"
	[ "$TUI_W" = 120 ] || screen | tail -n 1 | grep -q -F '>  u: undo' ||
		fail "$size: no mark where it is cut: $(screen | tail -n 1)"
	keys u
	wait_screen "undid"
	tui_quit
done
exit 0
