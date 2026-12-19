#!/bin/sh
# SPDX-License-Identifier: MIT
# The Message window in the Vim plugin as the TUI's pane (message-size.sh):
# beside Series a preview of g:carve_top_height lines whatever the
# message, so the diff stays put from commit to commit. The focus grows
# it to two fifths of the screen, a height set there with Ctrl-W stays
# for the session, and leaving puts the preview back and the diff on the
# lines it showed. A draft not written survives the focus going
# elsewhere and a resize.
CARVE_TEST_LAYOUT=default
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
SERVE=$TESTS_DIR/../git-carve-serve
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
i=40
while [ $i -le 80 ]; do edit "l $i" "l $i new"; i=$((i + 10)); done

plugin=$(cd "$TESTS_DIR/../vim" && pwd)
tmux_sock
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 120 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Series: " 150

# vms_row <text>: the row of the first line with text
vms_row() {
	screen | grep -n -F -- "$1" | head -n 1 | cut -d: -f1
}

# vms_diff: the diff window's text, right of the Files window
vms_diff() {
	screen | awk '/^ Files/ { exit } /\|/ { print substr($0, index($0, "|") + 1) }'
}

# vms_until <what> <shell test>: wait until the test holds
vms_until() {
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ]; do
		eval "$2" && return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	fail "$1: $(screen)"
}

# vms_steady: wait until the diff is drawn the same twice in a row
vms_steady() {
	_was=
	vms_until "the diff never settles" \
		'_now=$(vms_diff); [ -n "$_now" ] && [ "$_now" = "$_was" ] || { _was=$_now; false; }'
}

# the preview: the same row for the diff from commit to commit
vim_focus series
keys j
wait_screen "Series: HEAD"
r0=$(vms_row " Message of")
keys j
wait_screen "Series: ~1"
[ "$(vms_row " Message of")" = "$r0" ] || fail "~1 moved it: $(screen)"
keys k k
wait_screen "Series: work tree"

# the cursor low in the diff, Message read, back: the same rows
vim_focus diff
keys : 6 0 Enter L
vms_steady
before=$(vms_diff)
small=$(vms_row " Message")
vim_focus message
vms_until "not grown from $small" '[ "$(vms_row " Message")" -ge 16 ]'
vim_focus diff
vms_until "not back to $small" '[ "$(vms_row " Message")" = "$small" ]'
vms_until "other rows than: $before" '[ "$(vms_diff)" = "$before" ]'

# a height set with Ctrl-W or :resize stays for the session
vim_focus message
vms_until "not grown" '[ "$(vms_row " Message")" -ge 16 ]'
# as Ctrl-W - does, which tmux would take for an option
keys : 'resize 10' Enter
vms_until "resize did nothing" '[ "$(vms_row " Message")" -lt 16 ]'
set=$(vms_row " Message")
vim_focus diff
vms_until "not back to $small" '[ "$(vms_row " Message")" = "$small" ]'
vim_focus message
vms_until "Ctrl-W lost, not $set" '[ "$(vms_row " Message")" = "$set" ]'

# a draft not written survives the focus elsewhere and a resize
keys i 'drv: not written yet' Escape
wait_screen "drv: not written yet"
vim_focus files
tmux -L "$TMUX_SOCK" resize-window -t t -x 100 -y 30
wait_screen "drv: not written yet"
vim_focus message
tmux -L "$TMUX_SOCK" resize-window -t t -x 120 -y 40
wait_screen "drv: not written yet"
screen | grep -q "Message.*not saved\|Message  (c commits" ||
	fail "the draft is gone: $(screen)"
exit 0
