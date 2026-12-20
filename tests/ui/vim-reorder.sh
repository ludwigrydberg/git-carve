#!/bin/sh
# SPDX-License-Identifier: MIT
# In the Vim plugin as in the TUI (reorder.sh): gp shows a marker in the
# Series window where the commit goes, j and k move it, Enter places it
# and Esc gives up; the question shows the series as it will be. gR drops
# the commit under the cursor, marks and the work tree row are refused,
# and u undoes.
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
	screen | awk 'f && /\(Y\)es/ { exit } f { print } /series then:/ { f = 1 }' |
		grep -oE '[ *] [0-9a-f]{7} [A-Z]: [a-z]+' | cut -c11- | tr '\n' '|'
}

vim_focus series
# the work tree row and marks are refused
keys 1G gR
wait_screen 'the work tree is no commit'
keys 2G m gR
wait_screen '1 commit marked: drop-commit takes one commit'
keys Escape
wait_screen 'marks cleared'

# gp: the marker where C is, then above A, Esc gives up
keys 2G gp
wait_match '^>  *-* [0-9a-f]* is here'
keys j j
wait_match '^>  *-* Move [0-9a-f]* here'
# the cursor on the marker shows no commit, whose echo asked for Enter
screen | grep -q 'Press ENTER' && fail "a prompt while placing: $(screen)"
screen | grep -A1 'Move [0-9a-f]* here' | tail -n 1 | grep -q 'A: one' ||
	fail "marker not above A: $(screen)"
keys Escape
wait_screen 'nothing moved'
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "Esc moved"
screen | grep -q 'is here\|here$' && fail "the marker stays: $(screen)"

# C on top of A, after the question with the series as it will be
keys 2G gp j j Enter
wait_match 'on top of [0-9a-f]* "A: one"? 2 commits get new ids'
want=$(vpreview)
[ "$want" = "B: two|C: three|A: one|" ] || fail "move preview: $want"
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
keys 2G gp j j j Enter
wait_screen 'is there already'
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
exit 0
