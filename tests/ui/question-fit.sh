#!/bin/sh
# SPDX-License-Identifier: MIT
# A question never loses its words or its answer keys. It opens in a
# framed dialog with the question whole over as many lines as it takes
# and the keys at its foot, short where the long ones do not fit. A
# resize while it is open draws it again for the new size. Too small for
# it, it is given up with nothing done and says how to try again. Wide
# characters wrap whole.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

echo base >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
echo b >>a.c
git commit -q -a -s -m "drv: signed"
echo c >>a.c
git commit -q -a -m "drv: a subject long enough that the question cannot hold it at 80"
echo d >>a.c
git commit -q -a -s -m "drv: on top"
tip=$(git rev-parse HEAD)
long=$(git log -1 --format=%h HEAD~1)

# qf_dialog: the lines inside the frame of the dialog as one line, the
# frame found from its title (ASCII lines)
qf_dialog() {
	screen | awk '/ y Confirm | y yes / { exit }
		c { l = substr($0, c + 2); sub(/ *xx?[^x]*$/, "", l); printf "%s ", l }
		!c && (i = index($0, "lq Signoff series")) { c = i }' |
		tr -s ' ' ' '
}

TUI_W=80 TUI_H=24 tui_start
wait_screen "Series: HEAD"
keys j
wait_screen "Series: ~1"
keys g t
wait_screen "y Confirm    n / Esc / Enter Cancel"
qf_dialog | grep -q -F "Add your Signed-off-by to $long \"drv: a subject long enough that the question cannot hold it at 80\"? 2 commits get new ids" ||
	fail "80x24: $(screen)"

# narrower while it is open: the question whole, the short keys
tui_resize 40 24
wait_screen "y yes   n/Esc/Enter no"
qf_dialog | grep -q -F "Add your Signed-off-by to $long \"drv: a subject long enough that the question cannot hold it at 80\"? 2 commits get new ids" ||
	fail "40x24: $(screen)"
# other keys wait on, and no key reaches the pane
keys x j k
wait_idle
screen | grep -q "y yes" || fail "closed by another key: $(screen)"
assert_eq "$(git rev-parse HEAD)" "$tip"
# too small: given up, nothing done, the way to try again said
tui_resize 30 8
wait_screen "terminal too small"
tui_resize 80 24
wait_screen "the question does not fit"
wait_screen "make the terminal larger and try again"
screen | grep -q 'y Confirm' && fail "still asking: $(screen)"
# y now only closes the message
keys y
wait_gone "the question does not fit"
wait_idle
assert_eq "$(git rev-parse HEAD)" "$tip"
# back at a size that holds it, the question again, which n declines
keys g t
wait_screen "y Confirm"
keys n
wait_screen "nothing rewritten"
assert_eq "$(git rev-parse HEAD)" "$tip"
tui_quit

# wide characters wrap whole
git commit -q --amend --allow-empty -m "drv: 日本語の件名はとても長いのでこの質問には入りません"
tip=$(git rev-parse HEAD)
git config carve.signoff true
TUI_LOCALE=C.UTF-8 TUI_W=50 TUI_H=24 tui_start
wait_screen "Series: HEAD"
git commit -q --allow-empty -m "drv: unsigned on top"
tip=$(git rev-parse HEAD)
keys F5
wait_screen "unsigned on top"
keys j
wait_screen "Series: ~1"
keys g t
wait_screen "new ids"
# the subject over two lines of the dialog, its characters whole
screen | grep -q -F '│ 日本語の件名はとても長いのでこの質問には入り' &&
	screen | grep -q -F '│ ません"? 2 commits get new ids' ||
	fail "wide: $(screen)"
keys n
wait_screen "nothing rewritten"
assert_eq "$(git rev-parse HEAD)" "$tip"
tui_quit
exit 0
