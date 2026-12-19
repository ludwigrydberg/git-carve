#!/bin/sh
# SPDX-License-Identifier: MIT
# The Message pane has a preview of a fixed size and grows with the
# focus. At 80x24 it is its title line alone, with the subject. With
# room the draft has three rows and a commit six, whatever the length of
# the message, so that the first row of the diff stays put from commit
# to commit, with one diff or two and with all files or one. The focus
# grows it to two fifths of the terminal, o gives it the whole terminal,
# Ctrl-W j and k size it for the session and = puts it back. Back in
# the diff, its rows are the ones it had, also after the terminal was
# smaller meanwhile. Where the diff changed, the cursor is on the nearest
# line left and the marks are gone.
CARVE_TEST_LAYOUT=default
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

i=1
while [ $i -le 120 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
edit "l 2" "l 2 one"
git commit -q -a -m "drv: subject only"
edit "l 3" "l 3 two"
{
	echo "drv: a long explanation"
	echo
	i=1
	while [ $i -le 20 ]; do echo "why $i"; i=$((i + 1)); done
} >"$tmp/m"
git commit -q -a -F "$tmp/m"
edit "l 4" "l 4 three"
{
	echo "drv: trailers"
	echo
	echo "Fix it."
	echo
	for t in Reported-by Tested-by Reviewed-by Acked-by Signed-off-by; do
		echo "$t: T <t@t>"
	done
} >"$tmp/m"
git commit -q -a -F "$tmp/m"
i=40
while [ $i -le 80 ]; do edit "l $i" "l $i new"; i=$((i + 10)); done

# msz_row <text>: the row of the first line with text
msz_row() {
	screen | grep -n -F -- "$1" | head -n 1 | cut -d: -f1
}

# msz_diff: the rows of the diff pane below its title, in its column
msz_diff() {
	screen | awk '!c && /[0-9] Diff \(/ { c = index($0, "lq 3 Diff"); next }
		c && substr($0, c, 4) == "mqqq" { exit }
		c { print substr($0, c) }'
}

# msz_wait_rows <rows> <when>: wait until the diff shows those rows, as
# the screen is drawn again after a resize
msz_wait_rows() {
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ]; do
		[ "$(msz_diff)" = "$1" ] && return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	fail "other rows $2: $(msz_diff) before: $1"
}

# an empty draft at 80x24: the title line alone, the diff right below
TUI_W=80
TUI_H=24
tui_start
wait_screen "2 Message"
m=$(msz_row "2 Message")
d=$(msz_row "3 Diff (")
[ $((m + 1)) = "$d" ] || fail "80x24: more than one row: $(screen)"
screen | grep -q "No message yet" && fail "80x24: a hint: $(screen)"
# the focus: rows to read, the diff below, back with Tab
tui_focus Message
wait_screen "No message yet."
d2=$(msz_row "3 Diff (")
[ "$d2" -gt "$d" ] || fail "80x24: no room with the focus: $(screen)"
# a commit's message gets rows of the lists too, to read most of it
keys 1 j 2
wait_screen "Message of HEAD"
wait_screen "Reviewed-by: T"
tui_quit

# the first row of the diff stays from commit to commit, one diff or two,
# all files or one, at 80x24 and 120x40
for size in 80x24 120x40; do
	for layout in one two; do
		TUI_W=${size%x*}
		TUI_H=${size#*x}
		git config carve.layout $layout
		for all in false true; do
			git config carve.allFiles $all
			tui_start
			keys 1 j
			wait_screen "Message of HEAD"
			r0=$(msz_row "Commit HEAD")
			keys j
			wait_screen "Message of ~1"
			[ "$(msz_row "Commit ~1")" = "$r0" ] ||
				fail "$size $layout $all: ~1 moved: $(screen)"
			keys j
			wait_screen "Message of ~2"
			[ "$(msz_row "Commit ~2")" = "$r0" ] ||
				fail "$size $layout $all: ~2 moved: $(screen)"
			tui_quit
		done
	done
done
git config carve.layout one
git config carve.allFiles false

# with room: three rows for the draft, the hint in one line
TUI_W=120
TUI_H=40
tui_start
wait_screen "No message yet: 2 goes to it."
m=$(msz_row "2 Message")
d=$(msz_row "3 Diff (")
[ $((m + 3)) = "$d" ] || fail "120x40: not three rows: $(screen)"
# a mark halfway down, the cursor at the bottom of the view, Message
# read, zoomed, smaller, back: the same rows
tui_focus Diff
keys : n 6 0 Enter m L
wait_screen "[1 marked]"
wait_idle
before=$(msz_diff)
[ -n "$before" ] || fail "no diff rows: $(screen)"
tui_focus Message
wait_screen "No message yet."
# two fifths of 40 rows
[ "$(($(msz_row "3 Diff (") - $(msz_row "2 Message")))" = 16 ] ||
	fail "not 16 rows with the focus: $(screen)"
keys o
wait_gone "3 Diff ("
keys o C-w k k =
wait_screen "the default layout"
keys k k Enter
wait_idle
small=$(($(msz_row "3 Diff (") - $(msz_row "2 Message")))
[ "$small" = 14 ] || fail "Ctrl-W k k: $small rows: $(screen)"
tui_focus Diff
wait_screen "[1 marked]"
msz_wait_rows "$before" "after Message"
# the size set stays for the session
tui_focus Message
wait_idle
[ "$(($(msz_row "3 Diff (") - $(msz_row "2 Message")))" = 14 ] ||
	fail "the size set is lost: $(screen)"
# a smaller terminal meanwhile: the cursor in view, then the rows again
tui_resize 120 26
tui_focus Diff
wait_screen "[1 marked]"
screen | grep -q '^x.*x>' || screen | grep -q '^.*x> ' ||
	fail "smaller: the cursor out of view: $(screen)"
tui_resize 120 40
msz_wait_rows "$before" "with the room back"
# the diff changed meanwhile, its marked line gone: the marks dropped,
# the cursor on its line (the nearest one left)
tui_focus Message
wait_active Message
edit "l 60 new" "l 60"
keys F5
wait_gone "+l 60 new"
tui_focus Diff
wait_gone "[1 marked]"
screen | grep -q 'x>    72    72  l 72' ||
	fail "not on its line: $(screen)"
tui_quit
exit 0
