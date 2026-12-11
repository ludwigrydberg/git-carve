#!/bin/sh
# SPDX-License-Identifier: MIT
# D draws a diff's lines as the diff panes do: tab stops count after the
# + or - column, so a line indented with a tab and one with eight spaces
# line up, and whitespace errors on added lines are marked. gl shows a tab
# as > and its padding and a trailing space as . in the diff panes and in
# D (an arrow and a dot with UTF-8).
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

printf 'a\n' >f.c
commit_all base
printf 'a\n\tint tab;\n        int spc;\nend  \n' >f.c
commit_all ws

# col <text>: the screen column where text starts on its row
col() {
	screen | grep -- "$1" | head -1 | awk -v t="$1" '{ print index($0, t) }'
}

tui_start
keys D
wait_screen "int spc;"
[ "$(col "int tab;")" = "$(col "int spc;")" ] ||
	fail "D: tab at $(col "int tab;"), spaces at $(col "int spc;")"
keys q

# gl in the diff of the commit, then in D
tui_focus Series
wait_active Series
tui_focus "f.c"
wait_screen "int spc;"
keys g l
wait_screen "whitespace shown: a tab as >, a trailing space as ."
wait_match ">       int tab;" || fail "no tab mark: $(screen)"
wait_screen "end.."
keys D
wait_match "+>       int tab;" || fail "no tab mark in D: $(screen)"
keys q
keys g l
wait_screen "whitespace not shown"
wait_gone "end.."
tui_quit
