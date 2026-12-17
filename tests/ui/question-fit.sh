#!/bin/sh
# SPDX-License-Identifier: MIT
# A question never loses its answer keys. At 80x24 a long subject is
# shortened, with ~ (or an ellipsis in UTF-8) in place of the rest, and
# the words of the question stay whole. Narrower it goes on over up to
# three lines, with the subject whole if they hold it. A resize while it is open draws it again and it waits on. Too
# narrow for it, it says so and only Esc answers, a no. Wide characters
# are cut whole.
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

# question_bottom <n>: the last n rows of the screen as one line
question_bottom() {
	screen | tail -n "$1" | tr -s ' \n' '  '
}

TUI_W=80 TUI_H=24 tui_start
wait_screen "Series: HEAD"
keys j
wait_screen "Series: ~1"
keys g t
wait_screen "new ids [y/N]"
screen | tail -n 1 | grep -q -E "^Add your Signed-off-by to $long \"drv: a subj[a-z ]*~\"\? 2 commits get new ids \[y/N\]" ||
	fail "80x24: $(screen | tail -n 1)"

# narrower while it is open: over three lines, its words and the subject
# whole
tui_resize 44 24
wait_screen "new ids [y/N]"
question_bottom 3 | grep -q -E "^Add your Signed-off-by to $long \"drv: a subject long enough that the question cannot hold it at 80\"\? 2 commits get new ids \[y/N\] ?$" ||
	fail "44x24: $(screen | tail -n 3)"
# narrower: the subject shortened to keep it within three lines
tui_resize 30 24
wait_screen '~"? 2'
question_bottom 3 | grep -q -E "^Add your Signed-off-by to $long \"drv: a subj[a-z ]*~\"\? 2 commits get new ids \[y/N\] ?$" ||
	fail "30x24: $(screen | tail -n 3)"
# too narrow: it says so, and y does nothing
tui_resize 14 24
wait_screen "wider"
keys y
wait_idle
assert_eq "$(git rev-parse HEAD)" "$tip"
# back: the question again, which n declines
tui_resize 80 24
wait_screen "new ids [y/N]"
keys n
wait_screen "nothing rewritten"
assert_eq "$(git rev-parse HEAD)" "$tip"
# Esc while too narrow declines too
keys g t
wait_screen "new ids [y/N]"
tui_resize 14 24
wait_screen "wider"
keys Escape
wait_gone "wider"
tui_resize 80 24
wait_screen "Series: ~1"
screen | grep -q 'y/N' && fail "still asking: $(screen | tail -n 2)"
assert_eq "$(git rev-parse HEAD)" "$tip"
tui_quit

# two marked commits: named by their subjects where three lines hold
# them, else counted over a list of them (rewrite-list.sh)
git commit -q --amend -m "drv: on top, with a subject long enough to take a line"
tip=$(git rev-parse HEAD)
TUI_W=80 TUI_H=24 tui_start
wait_screen "Series: HEAD"
keys m m
wait_screen "2 commits marked"
keys g t
wait_screen "[y/N]"
question_bottom 3 | grep -q -E 'to 2 commits \("drv: a subj[^"]*", "drv: on top[^"]*"\)\? 2 commits get new ids \[y/N\]' ||
	fail "80x24 marked: $(screen | tail -n 3)"
keys n
wait_screen "nothing rewritten"
tui_resize 40 24
wait_idle
keys g t
wait_screen "Enter: yes"
# the question whole over three lines of the box
screen | awk '!c && (c = index($0, "x Add your")) { n = 3 }
	n-- > 0 { printf "%s ", substr($0, c + 2, 28) }' | tr -s ' ' ' ' |
	grep -q -F 'to 2 commits? 2 commits get new ids ' ||
	fail "40x24 marked: $(screen)"
screen | grep -q -E 'x \* [0-9a-f]{7} drv: a subj' ||
	fail "40x24 marked, no row: $(screen)"
keys Escape
wait_screen "nothing rewritten"
assert_eq "$(git rev-parse HEAD)" "$tip"
tui_quit

# wide characters, cut whole, and an ellipsis in UTF-8
git commit -q --amend --allow-empty -s -m "drv: 日本語の件名はとても長いのでこの質問には入りません"
tip=$(git rev-parse HEAD)
head=$(git log -1 --format=%h)
git config carve.signoff true
TUI_LOCALE=C.UTF-8 TUI_W=80 TUI_H=24 tui_start
wait_screen "Series: HEAD"
git commit -q --allow-empty -m "drv: unsigned on top"
keys F5
wait_screen "unsigned on top"
keys j
wait_screen "Series: ~1"
keys g t
wait_screen "new ids [y/N]"
screen | tail -n 1 | grep -q -E "^Add your Signed-off-by to $head \"drv: 日本語[^\"]*…\"\? 2 commits get new ids \[y/N\]" ||
	fail "wide: $(screen | tail -n 1)"
keys n
wait_screen "nothing rewritten"
tui_quit
exit 0
