#!/bin/sh
# SPDX-License-Identifier: MIT
# 1 to 4 go to the panes as tmux numbers its panes, Series, Message, the
# diff and Files, and ` back to the pane before. Each frame shows its
# number dim. A hidden pane shows again, a zoom stays, and in Ctrl-W's
# resizing a number picks the pane to resize. Where text is typed (the :
# prompt, / search and the Files filter) a digit stays text.
CARVE_TEST_LAYOUT=default
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

i=1
while [ $i -le 30 ]; do echo "line $i"; i=$((i + 1)); done >a.c
cp a.c b12.c
commit_all base
sed 's/^line 12$/line 12 changed/; s/^line 24$/line 24 changed/' a.c >t &&
	mv t a.c
echo more >>b12.c

tui_start
wait_screen "work tree"
# the numbers in the frames, dim before the titles
wait_screen "lq 1 Series: work tree"
wait_screen "lq 2 Message"
wait_screen "lq 4 Files"
wait_screen "lq 3 Diff (unstaged): a.c"

keys 4
wait_active "Files"
keys 3
wait_active "Diff (unstaged): a.c"
keys 2
wait_active "Message"
# ` goes back, also from the Message pane
keys '`'
wait_active "Diff (unstaged): a.c"
keys '`'
wait_active "Message"
keys 1
wait_active "Series: work tree"

# a hidden pane shows again
keys g S
wait_gone "1 Series"
keys 1
wait_active "Series: work tree"
keys g c
wait_gone "2 Message"
keys 2
wait_active "Message"

# a zoom stays and shows the pane gone to
keys 4 o
wait_screen "zoomed in"
keys 3
wait_active "Diff (unstaged): a.c"
wait_screen "[zoom]"
screen | grep -q '4 Files' && fail "Files shown while zoomed: $(screen)"
keys o
wait_screen "4 Files"

# where text is typed a digit is text: the : prompt, / search and the
# Files filter
keys : n 2 4 Enter
wait_cursor 'line 24 changed'
wait_active "Diff (unstaged): a.c"
keys / 1 2 Space c Enter
wait_cursor 'line 12 changed'
wait_active "Diff (unstaged): a.c"
keys 4 / 1 2
wait_active "Files: /12"
keys Enter
wait_screen "1 file matches /12"
keys Escape
wait_screen "filter cleared"

# in Ctrl-W's resizing a number picks the pane to resize, and the
# resizing goes on
keys C-w
wait_screen "RESIZE"
keys 3
wait_active "Diff (unstaged)"
wait_screen "RESIZE"
keys Enter
wait_gone "RESIZE"
tui_quit

# with two diff panes 3 goes from one to the other
git config carve.layout two
# one file, the bar of a file would read as an active title
git config carve.allFiles false
tui_start
wait_screen "lq 3 Unstaged: a.c"
wait_screen "lq 3 Staged: a.c"
keys 4 3
wait_active "Unstaged: a.c"
keys 3
wait_active "Staged: a.c"
keys 4 3
wait_active "Staged: a.c"
tui_quit
