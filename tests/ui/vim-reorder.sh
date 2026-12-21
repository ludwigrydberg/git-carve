#!/bin/sh
# SPDX-License-Identifier: MIT
# In the Vim plugin as in the TUI (reorder.sh): gp moves the commit
# through the Series window, each commit once in the order it would have,
# its row with an arrow to its id four columns to the right of the
# others. j and k swap it, gg and G take it to the ends, it stops at both,
# Enter asks about the order shown, back where it was it says nothing
# moved, and Esc gives up with the mappings and the view as before. The
# question shows the series as it will be. gR drops the commit under the
# cursor, marks and the work tree row are refused, and u undoes. Then in
# UTF-8 with gp rebound.
CARVE_TEST_LAYOUT=default
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

i=1
while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
edit "l 10" "l 10 A"
commit_all "A: one"
edit "l 20" "l 20 B"
commit_all "B: two"
edit "l 30" "l 30 C"
commit_all "C: three"
tip=$(git rev-parse HEAD)

plugin=$(cd "$TESTS_DIR/../vim" && pwd)
tmux_sock
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 120 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	--cmd 'set ttimeout ttimeoutlen=50' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Series: HEAD" 150

# vpreview: the subjects the open question shows newest first, without
# the dropped one
vpreview() {
	wait_screen 'y Confirm'
	screen | awk 'f && /y Confirm/ { exit } f { print } /series then:/ { f = 1 }' |
		grep -oE '[ *] [0-9a-f]{7} [A-Z]: [a-z]+' | cut -c11- | tr '\n' '|'
}

# vr_rows: the subjects of the Series window top down, > before the one
# moved
vr_rows() {
	screen | sed -n -E 's/^ -+> [0-9a-f]{7} ([A-Z]: [a-z]+).*/>\1/p
		s/^ (─)+▶ [0-9a-f]{7} ([A-Z]: [a-z]+).*/>\2/p
		s/^[ *][ !+](HEAD|~[0-9]+)? *[0-9a-f]{7} ([A-Z]: [a-z]+).*/\2/p' |
		tr '\n' '|'
}
# vr_rows_are <rows>: until the window shows them
vr_rows_are() {
	n=0
	while [ "$(vr_rows)" != "$1" ]; do
		[ $n -lt 50 ] || fail "rows $(vr_rows), not $1: $(screen)"
		sleep 0.1
		n=$((n + 1))
	done
}
# vr_col <subject>: the column of the id of the commit with that subject
vr_col() {
	screen | cut -d '|' -f 1 | awk -v s="$1" 'NR > 1 && index($0, s) {
		match($0, /[0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f] /)
		print RSTART; exit }'
}
# vr_eval <expr>: its value in the window in focus
vr_eval() {
	rm -f "$tmp/eval"
	keys ":call writefile([string($1)], '$tmp/eval')" Enter
	n=0
	while [ ! -s "$tmp/eval" ]; do
		[ $n -lt 50 ] || fail "no value of $1"
		sleep 0.1
		n=$((n + 1))
	done
	cat "$tmp/eval"
}

vim_focus series
# the work tree row and marks are refused
keys 1G gR
wait_screen 'the work tree is no commit'
keys 2G m gR
wait_screen '1 commit marked: drop-commit takes one commit'
keys Escape
wait_screen 'marks cleared'

# gp on C: it stays, its row with the arrow, then one j gives B C A
keys 2G gp
vr_rows_are ">C: three|B: two|A: one|"
wait_screen "Series - Move commit  HEAD  1/3"
wait_screen "j/k Move   Enter Preview   Esc Cancel"
keys j
vr_rows_are "B: two|>C: three|A: one|"
wait_screen "Move commit  2/3"
[ "$(vr_col "C: three")" = $(($(vr_col "B: two") + 4)) ] ||
	fail "C not four columns in: $(screen | head -n 6)"
# the cursor on it shows no commit, whose echo asked for Enter
screen | grep -q 'Press ENTER' && fail "a prompt while placing: $(screen)"
# the bottom stops it
keys j j
vr_rows_are "B: two|A: one|>C: three|"
keys Escape
wait_screen 'nothing moved'
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "Esc moved"
vr_rows_are "C: three|B: two|A: one|"
[ "$(vr_col "C: three")" = 9 ] || fail "C stays indented: $(screen | head -n 6)"
[ "$(vr_eval "maparg('j', 'n') .. maparg('G', 'n') .. maparg('gg', 'n')")" = "''" ] ||
	fail "a mapping of placing stays"

# from B: up, down past where it was, the ends, and back where it was
# Enter moves nothing and leaves no undo entry
undo=$(carve undo --list 2>&1)
keys 3G gp
vr_rows_are "C: three|>B: two|A: one|"
keys k
vr_rows_are ">B: two|C: three|A: one|"
keys k
vr_rows_are ">B: two|C: three|A: one|"
keys j j
vr_rows_are "C: three|A: one|>B: two|"
keys gg
vr_rows_are ">B: two|C: three|A: one|"
keys G
vr_rows_are "C: three|A: one|>B: two|"
keys Up
vr_rows_are "C: three|>B: two|A: one|"
keys Enter
wait_screen 'nothing moved'
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "back moved"
[ "$(carve undo --list 2>&1)" = "$undo" ] || fail "an undo entry for nothing"

# while a commit is placed only its keys act: gR, the list after g and
# gp again neither drop nor move another commit, and Esc gives back the
# order, the cursor, a buffer mapping of the user and the repository
vr_state() { git rev-parse HEAD; git write-tree; git status --porcelain; carve undo --list 2>&1; }
state=$(vr_state)
keys ":nnoremap <buffer> G <Cmd>echo 'my G'<CR>" Enter
vr_map="maparg('G', 'n', 0, 1)->filter({k -> index(['rhs', 'buffer', 'noremap', 'silent', 'nowait', 'expr'], k) >= 0})"
mine=$(vr_eval "$vr_map")
keys ":2" Enter gp j
vr_rows_are "B: two|>C: three|A: one|"
keys gR
wait_screen 'moving a commit: j/k Move   Enter Preview   Esc Cancel'
screen | grep -q 'Drop' && fail "gR asked while placing: $(screen)"
vr_rows_are "B: two|>C: three|A: one|"
keys g '?'
wait_screen 'Keys in the'
keys R
wait_screen 'moving a commit'
screen | grep -q 'Drop' && fail "the list dropped while placing: $(screen)"
keys gp
wait_screen 'moving a commit'
vr_rows_are "B: two|>C: three|A: one|"
keys Escape
wait_screen 'nothing moved'
vr_rows_are "C: three|B: two|A: one|"
[ "$(vr_state)" = "$state" ] || fail "placing changed the repository"
[ "$(vr_eval "$vr_map")" = "$mine" ] ||
	fail "G not the user's again: $(vr_eval "$vr_map") not $mine"
[ "$(vr_eval "maparg('j', 'n') .. maparg('k', 'n')")" = "''" ] ||
	fail "a key of placing stays"
[ "$(vr_eval "line('.')")" = 2 ] || fail "the cursor moved"
# j moves the cursor again, without an error
keys j
wait_screen "Series: ~1"
screen | grep -q 'E716' && fail "an error after placing: $(screen)"
keys ":nunmap <buffer> G" Enter

# only y approves: Enter twice declines, sent together and one at a
# time, as n N and Esc do, and other keys wait on and reach no window
keys 2G gp j Enter Enter
wait_screen 'nothing moved'
keys 2G gp j Enter
wait_screen 'y Confirm    n / Esc / Enter Cancel'
keys x j k G
keys Enter
wait_gone 'y Confirm'
wait_screen 'nothing moved'
for vr_no in n N Escape; do
	keys 2G gp j Enter
	wait_screen 'y Confirm'
	keys "$vr_no"
	wait_gone 'y Confirm'
	wait_screen 'nothing moved'
done
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "a no moved"
[ "$(carve undo --list 2>&1)" = "$undo" ] || fail "an undo entry for a no"
[ "$(vr_eval "line('.') .. win_getid()")" = "$(vr_eval "2 .. win_getid()")" ] ||
	fail "a key moved the cursor"
# Y moves, with one undo entry
keys 2G gp j Enter
wait_screen 'y Confirm'
keys Y
wait_match 'moved [0-9a-f]* "C: three" on top of'
[ "$(carve undo --list 2>&1 | grep -c move-commit)" = $(($(printf '%s\n' "$undo" | grep -c move-commit) + 1)) ] ||
	fail "undo entries: $(carve undo --list 2>&1)"
keys u
wait_screen 'undid move-commit'
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "undo the Y move"
vim_focus series

# C on top of A, after the question with the series as it will be
keys 2G gp j Enter
wait_match 'on top of [0-9a-f]* "A: one"? 2 commits get new ids'
want=$(vpreview)
[ "$want" = "B: two|C: three|A: one|" ] || fail "move preview: $want $(screen)"
keys y
wait_match 'moved [0-9a-f]* "C: three" on top of'
[ "$(series_subjects)" = "$want" ] || fail "moved: $(series_subjects)"
keys u
wait_screen 'undid move-commit'
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "undo the move"

# gR on B drops it, u brings it back
vim_focus series
keys 3G gR
wait_match 'Drop [0-9a-f]* "B: two"? 1 commit gets a new id'
want=$(vpreview)
[ "$want" = "C: three|A: one|" ] || fail "drop preview: $want"
keys y
wait_match 'dropped [0-9a-f]* "B: two"'
[ "$(series_subjects)" = "$want" ] || fail "dropped: $(series_subjects)"
keys u
wait_screen 'undid drop-commit'
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "undo the drop"

# a published commit is neither dropped nor a place to move to
git tag pub HEAD~1
keys F5
vim_focus series
keys 4G gR
wait_screen 'is published (pub): git carve does not rewrite it'
# the only commit it can move among: j stays, Enter moves nothing
keys 2G gp
wait_screen "Move commit  HEAD  1/1"
keys j Enter
wait_screen 'nothing moved'
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "published history rewritten"
git tag -d pub >/dev/null

# a drop that leaves a later commit empty names it, and it goes too. The
# commits come before F5, whose status may write the index meanwhile
edit "l 5" "l 5 E"
commit_all "E: five"
edit "l 5 E" "l 5"
commit_all "F: six"
f=$(git rev-parse --short=7 HEAD)
keys F5
wait_screen "$f"
vim_focus series
keys 3G gR
if git_can merge-tree-stream; then
	wait_match 'Drop [0-9a-f]* "E: five"? No commit gets a new id'
	wait_screen 'is left empty and goes too'
	screen | grep -q -- "- $f F: six" || fail "the empty one not marked: $(screen)"
	[ "$(vpreview)" = "C: three|" ] || fail "empty preview: $(vpreview)"
else
	# only the rebase can tell
	wait_match 'Drop [0-9a-f]* "E: five"? 1 commit gets a new id'
	wait_screen 'may be left empty and go too'
fi
keys y
wait_match 'dropped [0-9a-f]* "E: five"; 1 commit left empty went too'
[ "$(series_subjects)" = "C: three|B: two|A: one|" ] ||
	fail "emptied: $(series_subjects)"

# a result wider than the screen is cut to a line, its keys kept: a line
# that wraps asks for Enter, which took the next key. Debian loads no
# defaults.vim, so showcmd is set here as it is by default elsewhere.
keys ":set showcmd ruler" Enter
keys ":call carve#state#Say(repeat('x', 200) .. ' moved  u: undo')" Enter
wait_match '^x*~  u: undo *$'
[ "$(screen | grep '~  u: undo' | sed 's/ *$//' | awk '{ print length }')" -lt 109 ] ||
	fail "into the columns of showcmd: $(screen | tail -n 2)"
screen | grep -q 'Press ENTER' && fail "a long message asked for Enter: $(screen | tail -n 4)"

# UTF-8, the arrow of lines, and gp rebound
tmux -L "$TMUX_SOCK" kill-server
git reset -q --hard "$tip"
tmux_sock
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 120 -y 40 -s t \
	"LC_ALL=en_US.UTF-8 TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	--cmd 'set ttimeout ttimeoutlen=50 encoding=utf-8' \
	--cmd 'let g:carve_keys = {\"move-commit\": \"gP\", \"drop-commit\": \"gX\"}' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
wait_screen "Series: HEAD" 150
vim_focus series
keys 2G gP j
vr_rows_are "B: two|>C: three|A: one|"
wait_screen "Series — Move commit  2/3"
# the rebound drop is refused too
keys gX
wait_screen 'moving a commit'
screen | grep -q 'Drop' && fail "gX asked while placing: $(screen)"
vr_rows_are "B: two|>C: three|A: one|"
screen | grep -q '^ ─────────▶ [0-9a-f]\{7\} C: three' ||
	fail "no arrow of lines: $(screen | head -n 6)"
keys Enter
wait_match 'on top of [0-9a-f]* "A: one"'
keys y
wait_match 'moved [0-9a-f]* "C: three" on top of'
[ "$(series_subjects)" = "B: two|C: three|A: one|" ] ||
	fail "rebound: $(series_subjects)"
exit 0
