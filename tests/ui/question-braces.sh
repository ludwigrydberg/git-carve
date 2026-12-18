#!/bin/sh
# SPDX-License-Identifier: MIT
# A question shows a subject or a path as it is: {undo} or {help} in it
# is no key name. The key of the undo hint at a question's end is still
# the key in effect. At 80x24 and 120x40.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

echo base >a.c
echo b >'{undo}.c'
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
git commit -q --allow-empty -m "d: {undo}{help}"
git commit -q --allow-empty -m "drv: on top"
echo changed >>'{undo}.c'
tip=$(git rev-parse HEAD)

for size in 80x24 120x40; do
	TUI_W=${size%x*}
	TUI_H=${size#*x}
	tui_start
	wait_screen "Series: work tree"
	keys j j g t
	wait_screen "Add your Signed-off-by to $(git rev-parse --short=7 HEAD~1) \"d: {undo}{h"
	keys n
	wait_screen "nothing rewritten"
	keys k k
	keys 4
	wait_screen "M {undo}.c"
	keys d
	wait_screen "Discard all unstaged changes of {undo}.c? (u undoes it) [y/N]"
	keys n
	wait_screen "not discarded"
	tui_quit
done
assert_eq "$(git rev-parse HEAD)" "$tip"
[ "$(tail -n 1 '{undo}.c')" = changed ] || fail "discarded"
exit 0
