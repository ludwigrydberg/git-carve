#!/bin/sh
# SPDX-License-Identifier: MIT
# After g a menu lists the keys that follow it in the pane in focus and
# what each does, the keys as bound. A key from it runs its action and
# Esc closes it. A resize while it is open draws it again. Where it does
# not fit the line at the bottom lists the keys instead. The same at
# 80x24 and 120x40.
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
echo e >>a.c
echo f >b.c
git add b.c
echo g >>b.c
git config carve.keys.all-files gF

# menu_has <key> <text>: a row of the menu
menu_has() {
	screen | grep -q -F "x $1  $2" ||
		fail "no $1 $2: $(screen | tail -n 16)"
}
# menu_lacks <key>: no row of the menu for it
menu_lacks() {
	screen | grep -q -E "^x $1  " && fail "$1 listed: $(screen | tail -n 16)"
	return 0
}

for size in 80x24 120x40; do
	TUI_W=${size%x*}
	TUI_H=${size#*x}
	tui_start
	wait_screen "Series"

	# Series: its own keys, not those of a diff
	keys g
	wait_screen "Keys in the Series pane after g"
	wait_screen "Esc: close"
	menu_has gs "squash commits into an older one"
	menu_has gt "your Signed-off-by on a commit or the marked ones"
	menu_lacks gm
	menu_lacks gi
	# by letter, lower case first
	[ "$(screen | sed -n 's/^x \(g[a-zA-Z]\)  .*/\1/p' | tr '\n' ' ')" = \
		"gg gp gR gs gS gt gT " ] || fail "order: $(screen | tail -n 10)"
	keys Escape
	wait_gone "Esc: close"

	# the diff: the rebound key, and a key from the menu runs
	keys 3
	wait_screen "Diff"
	keys g
	wait_screen "Keys in the diff after g"
	menu_has gm "mark a changed line and its pair"
	menu_has gF "one file at a time, or the diffs of all files"
	menu_lacks gD
	menu_lacks gs
	keys F
	wait_gone "Esc: close"
	wait_screen "one file at a time"

	# Files: an untracked file can be ignored from here only
	keys 4
	wait_screen "Files"
	keys g
	wait_screen "Keys in the Files pane after g"
	menu_has gi "never list this untracked file again"
	menu_lacks gm

	# a resize while it is open draws it again
	tui_resize 100 30
	wait_screen "Keys in the Files pane after g"
	menu_has gi "never list this untracked file again"
	keys Escape
	wait_gone "Esc: close"
	tui_quit
done

# too small for the box: the line at the bottom, and a key still runs
TUI_W=80 TUI_H=24
tui_start
tui_resize 40 10
wait_gone "Files"
keys g
wait_screen "g:  "
screen | grep -q "Esc: close" && fail "a box at 40x10: $(screen)"
keys Escape
wait_gone "g:  "
keys 3
wait_idle
keys g
wait_screen "g:  "
keys F
wait_screen "one file at a time"
tui_quit
