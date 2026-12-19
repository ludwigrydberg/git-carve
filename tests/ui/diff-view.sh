#!/bin/sh
# SPDX-License-Identifier: MIT
# Where the diff cursor and the view go. Nothing moves unless the key is
# a move, and the user stays close to the lines they changed:
# - a file seen for the first time starts at its first change
# - Space goes on to the next change, and the view shows what follows
#   it (the cursor stays out of the bottom third of the pane)
# - u goes to what the undo brought back
# - back from the editor the cursor is on the same line at the same height
# - more context shows the cursor's hunk whole, less keeps the line
# - a file the cursor comes back to shows where it was left, also by } {
# - a small diff shows from its top when W adds the context above
. "$(dirname "$0")/../lib-tmux.sh"
# the diff of all files, as users start
CARVE_TEST_LAYOUT=default
new_repo

i=1
while [ $i -le 300 ]; do echo "line $i"; i=$((i + 1)); done >a.c
cp a.c b.c
commit_all base
for f in a.c b.c; do
	awk -v f=$f '{ if (NR % 30 == 0) print f " changed " NR; else print }' \
		$f >x && mv x $f
done

# the editor changes a line between two changes, as the user would
cat >"$tmp/editor" <<X
#!/bin/sh
for f; do :; done
awk '{ if (NR == 255) print "edited 255"; else print }' "\$f" >"\$f.x" &&
	mv "\$f.x" "\$f"
X
chmod +x "$tmp/editor"
export GIT_EDITOR="$tmp/editor" EDITOR="$tmp/editor"

# The diff cursor's row of the screen and its text
at_cursor() {
	screen | grep -n "xx>" | sed 's/  *x$//'
}

# on_cursor <regex>: the cursor's row matches
on_cursor() {
	at_cursor | grep -q -- "$1" ||
		fail "cursor not on '$1' but '$(at_cursor)': $(screen)"
}

# same_cursor <at_cursor before>: the cursor's line is on the same row
same_cursor() {
	[ "$(at_cursor)" = "$1" ] ||
		fail "the cursor moved from '$1' to '$(at_cursor)': $(screen)"
}

# The rows of the Diff pane: from below its title to above its frame,
# the bottom line in the column of the pane, below frames beside it
pane_rows() {
	_t=$(screen_row "Diff (")
	_b=$(screen | awk -v t="$_t" 'NR == t { c = index($0, "lq 3 Diff") }
		NR > t && c && substr($0, c, 4) == "mqqq" { print NR; exit }')
	echo "$_t $_b"
}

# out_of_bottom: the cursor is not in the bottom third of the Diff
# pane's rows, below the title and the bar of the file at the top
out_of_bottom() {
	pane_rows >"$tmp/rows"
	read -r _t _b <"$tmp/rows"
	_h=$((_b - _t - 2))
	_c=$(($(at_cursor | cut -d: -f1) - _t - 2))
	[ "$_c" -lt $((_h - _h / 3)) ] ||
		fail "cursor at row $_c of $_h, in the bottom third: $(screen)"
}

tui_start
tui_focus "Diff"
# first visit: the first change
on_cursor "-line 30$"

step_keys : 2 4 0 Enter
on_cursor "+a.c changed 240"
out_of_bottom

# Space: on to the next change, what follows it in view, the line
# staged still on screen
step_keys Space
wait_screen "staged 1 line"
on_cursor "-line 270"
out_of_bottom
screen | grep -q " 240  a.c changed 240" || fail "line 240 gone: $(screen)"

# u: on what came back
step_keys u
wait_screen "undid"
on_cursor "+a.c changed 240"
at=$(at_cursor)

# back from the editor: the same line at the same height
step_keys e
wait_screen "edited 255"
same_cursor "$at"

# more context: the same line, its hunk whole on the screen
step_keys + + +
wait_screen "[-U6]"
on_cursor "+a.c changed 240"
screen | grep -q "@@ -234,13 +234,13 @@" || fail "hunk head hidden: $(screen)"
screen | grep -q " 246  *246  line 246" || fail "hunk end hidden: $(screen)"
out_of_bottom
step_keys - - -
wait_gone "[-U6]"
on_cursor "+a.c changed 240"

# b.c starts at its first change, a.c is where it was left
tui_focus Files
step_keys j
wait_screen "Diff (unstaged): b.c"
tui_focus "Diff"
on_cursor "-line 30$"
tui_focus Files
step_keys k
wait_screen "Diff (unstaged): a.c"
tui_focus "Diff"
on_cursor "+a.c changed 240"

# } and { go to a file where it was left
step_keys "}"
wait_screen "Diff (unstaged): b.c"
on_cursor "-line 30$"
step_keys "{"
wait_screen "Diff (unstaged): a.c"
on_cursor "+a.c changed 240"
tui_quit

# one file at a time, a diff that fits shows from its top with -W
git checkout -q -- a.c b.c
{ echo "int f(void)"; echo "{"; i=1
  while [ $i -le 12 ]; do echo "	x$i();"; i=$((i + 1)); done
  echo "}"; } >f.c
git add f.c && git commit -q -m f
sed 's/x9()/X9()/' f.c >x && mv x f.c
git config carve.allFiles false
tui_start
tui_focus "Diff"
wait_screen "X9();"
step_keys W
wait_screen "[-W]"
wait_screen "int f(void)"
tui_quit
