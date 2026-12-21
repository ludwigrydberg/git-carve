#!/bin/sh
# SPDX-License-Identifier: MIT
# The commit pickers of f and t open on the commit that last touched the
# lines of the change (for an added line, the lines it replaces) where
# git blame names one commit of the list, and the footer says so. b
# moves the cursor there again. Lines of published history name none:
# the picker opens on HEAD, and b says where they come from. Enter takes
# the commit.
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

printf 'a\n' >a.c
commit_all base
printf 'one\ntwo\n' >b.c
commit_all "drv: add b"
printf 'c\n' >c.c
commit_all "drv: add c"
printf 'd\n' >d.c
commit_all "drv: add d"
printf 'ONE\ntwo\n' >b.c
printf 'C\n' >c.c

# the picker's cursor row, ">id subject"
picked() {
	_n=30
	until screen | grep -q ">[0-9a-f]\{7,\} $1"; do
		_n=$((_n - 1))
		[ "$_n" -gt 0 ] || fail "cursor not on $1: $(screen)"
		sleep 0.1
	done
}

tui_start
wait_screen "M b.c"
# f on one -> ONE
tui_focus "Unstaged:"
keys : o1 Enter v j f
wait_screen "A fixup! commit for which commit?"
picked "drv: add b"
wait_screen "b: git blame names this commit  Enter: choose  Esc: cancel"
# b after a move finds it again
keys k
picked "drv: add c"
keys b
picked "drv: add b"
keys Enter
wait_screen 'fixup! commit for "drv: add b" made'
[ "$(git log -1 --format=%s)" = "fixup! drv: add b" ] ||
	fail "subject: $(git log -1 --format=%s)"
[ "$(git show HEAD:b.c)" = "$(printf 'ONE\ntwo')" ] || fail "fixup content"

# t from the Files pane takes the whole change of c.c, the only file left
_n=4
until active_title | grep -q '^Files'; do
	_n=$((_n - 1))
	[ "$_n" -gt 0 ] || fail "no Files pane: $(screen)"
	step_keys Tab
done
wait_screen "M c.c"
keys t
wait_screen "Move all changes of c.c into which commit?"
picked "drv: add c"
wait_screen "b: git blame names this commit"
keys Enter
# the list closed under the question (W1.5)
wait_screen "y Confirm"
screen | grep -q "which commit?" && fail "the list under the question: $(screen)"
answer_rewrite
wait_screen 'moved all changes of c.c into "drv: add c"'
[ "$(git show HEAD~2:c.c)" = C ] || fail "t content: $(git log --stat)"
[ "$(git log -1 --format=%s HEAD~2)" = "drv: add c" ] || fail "t target"
[ -z "$(git status --porcelain)" ] || fail "left: $(git status --porcelain)"

# a line of published history: on HEAD, and b says so
git tag v0 "$(git rev-list --max-parents=0 HEAD)"
printf 'A\n' >a.c
keys r
wait_screen "M a.c"
keys t
wait_screen "Move all changes of a.c into which commit?"
picked "fixup! drv: add b"
keys b
wait_screen "b: the lines come from published history  Enter: choose  Esc: cancel"
picked "fixup! drv: add b"
keys Escape
wait_gone "which commit?"
tui_quit
