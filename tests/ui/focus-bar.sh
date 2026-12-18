#!/bin/sh
# SPDX-License-Identifier: MIT
# The bar at the bottom shows the keys that apply where the focus is: in
# Series on the work tree and on a commit, in the diffs of unstaged,
# staged and a commit's lines, in Files on unstaged, staged and a
# commit's files, and in the message pane. The keys are those bound,
# rebound ones too, and ?: keys ends every bar. The same at 80x24 and
# 120x40. What is wrong with a commit and its subject stay in view, and
# the keys before ? go for them. gm shows on a line with a pair only.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

printf 'a\nb\nc\n' >a.c
echo x >b.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
echo d >>a.c
commit_all "drv: one"
printf 'a\nB\nc\nd\n' >a.c
echo y >b.c
git add b.c

# focus_bar <pane key> <wait for> <bar>: focus a pane, then the bar
focus_bar() {
	keys "$1"
	wait_screen "$2"
	wait_screen "$3"
	screen | tail -n 2 | head -n 1 | grep -q -F -- "$3" ||
		fail "$TUI_W x $TUI_H, $2: $(screen | tail -n 2 | head -n 1)"
}

for size in 80x24 120x40; do
	# set for the rest of the loop: dash keeps no assignment before a
	# function
	TUI_W=${size%x*} TUI_H=${size#*x}
	tui_start
	wait_screen "Series"
	focus_bar 1 "Series: work tree" \
		"3: select lines  4: files  c: commit  u: undo  ?: keys"
	focus_bar 4 "Files" \
		"Enter: stage file  d: discard file  3: diff  u: undo  ?: keys"
	keys k
	focus_bar 4 "Files" "Enter: stage all  3: diff  u: undo  ?: keys"
	keys k
	focus_bar 4 "Files" "Enter: unstage file  3: diff  u: undo  ?: keys"
	keys j j
	focus_bar 3 "Diff (unstaged): a.c" \
		"Space: stage line  gm: pair  v: range  t: move  u: undo  ?: keys"
	# a context line has no pair
	keys : n 1 Enter
	focus_bar 3 "Diff (unstaged): a.c" \
		"Space: stage line  v: range  t: move  u: undo  ?: keys"
	focus_bar 2 "Message" "e: edit  c: commit  u: undo  ?: keys"
	# a commit: the keys first, then its id and subject, which keeps
	# its room at 80 columns while the keys before ? go
	cu="  u: undo" cd="  d: drop  u: undo"
	[ "$TUI_W" = 80 ] && cu='' cd=''
	focus_bar 1 "Series: work tree" "?: keys"
	keys j
	focus_bar 1 "Series: HEAD" \
		"HEAD  Enter: files  r: reword  s: split  E: open$cu  ?: keys - "
	focus_bar 3 "Commit HEAD" \
		"Space: take out  v: range  t: move$cd  ?: keys - "
	focus_bar 4 "Files" \
		"Enter: take out  3: diff  t: move  u: undo  ?: keys - "
	focus_bar 2 "Message of HEAD" "r: reword  u: undo  ?: keys - "
	screen | tail -n 2 | grep -q '"drv: one"' || fail "no subject"
	tui_quit
done

# what is wrong with a commit and its subject stay in view at 80
# columns, the keys before ? go for them
git config carve.signoff true
TUI_W=80 TUI_H=24 tui_start
wait_screen "Series"
keys 1 j
wait_screen "Series: HEAD"
wait_screen "no Signed-off-by of yours"
row=$(screen | tail -n 2 | head -n 1)
echo "$row" | grep -q "^ HEAD  Enter: files  ?: keys - no Signed-off-by of yours - [0-9a-f]* \"drv: one\"$" ||
	fail "80x24 info: $row"
tui_quit
git config --unset carve.signoff

# rebound keys are the ones shown
git config carve.keys.undo U
git config carve.keys.focus-diff F3
TUI_W=80 TUI_H=24 tui_start
wait_screen "Series"
focus_bar 1 "Series: work tree" \
	"F3: select lines  4: files  c: commit  U: undo  ?: keys"
tui_quit
exit 0
