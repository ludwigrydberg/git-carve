#!/bin/sh
# SPDX-License-Identifier: MIT
# T opens the trailer menu for what the Message pane shows. A person
# trailer, Signed-off-by too, lists you first and the people of the
# history's trailers, / filters them, and the last row always takes
# someone else typed as Name <email>. On a commit of the Series pane the
# trailer goes on it, on the marked commits on each, and on the work tree
# row into the message being written, Fixes with a commit chosen from a
# list. u undoes it on commits. The question names only the commits that
# do not have the trailer yet.
# The last entry tidies the block, on commits after showing it. Two
# Change-Ids in a block are a problem the Series pane shows.
# matrix: M36
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

echo a >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
echo b >>a.c
git commit -q -a -m "drv: b

Reviewed-by: Ann <ann@x>"
echo c >>a.c
git commit -q -a -s -m "drv: c"
echo d >>a.c
git commit -q -a -s -m "drv: d"
tip=$(git rev-parse HEAD)
trees=$(git log --format=%T up..HEAD)

tui_start
wait_screen "work tree"
# HEAD: Tested-by, Ann from the history
keys 1 g g j T
wait_screen "Add a trailer to $(git rev-parse --short=7 HEAD)"
keys j j Enter
wait_screen "Tested-by: who?"
keys /
wait_screen "filter:"
keys a n n Enter
wait_screen "(filter: ann)"
# the row to type someone else stays through the filter
wait_screen "Someone else: type Name <email>"
screen | grep -q 't@t>  (you)' && fail "the filter kept you: $(screen)"
keys Enter
answer_rewrite
wait_screen "added to 1 commit: Tested-by: Ann <ann@x>"
[ "$(git log -1 --format=%B)" = "drv: d

Signed-off-by: T <t@t>
Tested-by: Ann <ann@x>" ] || fail "HEAD: $(git log -1 --format=%B)"
[ "$(git log --format=%T up..HEAD)" = "$trees" ] || fail "the trees changed"
keys u
wait_screen "undid trailer"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "undo: not the old tip"

# HEAD: Reviewed-by, with nothing typed you come first, marked (you) on
# the screen only, and once though the history names you too
keys g g j T
wait_screen "Add a trailer to $(git rev-parse --short=7 HEAD)"
keys j Enter
wait_screen "Reviewed-by: who?"
wait_screen "T <t@t>  (you)"
you=$(screen | grep -n 'T <t@t>  (you)' | cut -d: -f1)
ann=$(screen | grep -n 'Ann <ann@x>' | tail -n 1 | cut -d: -f1)
[ "$you" -lt "$ann" ] || fail "you are not first: $(screen)"
keys Enter
answer_rewrite
wait_screen "added to 1 commit: Reviewed-by: T <t@t>"
[ "$(git log -1 --format=%B)" = "drv: d

Signed-off-by: T <t@t>
Reviewed-by: T <t@t>" ] || fail "HEAD: $(git log -1 --format=%B)"
keys u
wait_screen "undid trailer"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "undo: not the old tip"

# the two newest marked, Acked-by typed
keys g g j m m
wait_screen "2 commits marked"
keys T
wait_screen "Add a trailer to the 2 marked commits"
keys j j j Enter
wait_screen "Acked-by: who?"
keys G Enter
wait_screen "Acked-by: Name <email>:"
keys "Bo <bo@x>" Enter
# a few marked commits are named by their subjects
wait_screen 'new ids'
screen | grep -q -F '2 commits ("drv: d", "drv: c")? 2 commits get new ids' ||
	fail "marked question: $(screen | tail -n 2)"
answer_rewrite
wait_screen "added to 2 commits: Acked-by: Bo <bo@x>"
[ "$(git log --format=%B -2 | grep -c '^Acked-by: Bo <bo@x>$')" = 2 ] ||
	fail "marked: $(git log --format=%B -3)"
git log -1 --format=%B HEAD~2 | grep -q Acked-by && fail "~2 got it"
wait_screen "out of order now"

# the three newest marked, Acked-by Bo again: the question names only
# ~2, the one without it
keys g g j m m m
wait_screen "3 commits marked"
keys T
wait_screen "Add a trailer to the 3 marked commits"
keys j j j Enter
wait_screen "Acked-by: who?"
keys G Enter
wait_screen "Acked-by: Name <email>:"
keys "Bo <bo@x>" Enter
wait_screen "Add the trailer to $(git rev-parse --short=7 HEAD~2) \"drv: b\"? 3 commits get new ids"
acked=$(git rev-parse HEAD)
keys Escape
wait_screen "nothing rewritten"
[ "$(git rev-parse HEAD)" = "$acked" ] || fail "rewritten after Esc"
keys Escape
wait_screen "marks cleared"

# tidy HEAD from the menu's last entry: its new block first, Enter tidies
keys g g j T
wait_screen "Tidy the trailers: in order"
keys G Enter
wait_screen "Tidy the trailers of 1 commit as below?"
keys Enter
wait_screen "tidied the trailers of 1 commit"
[ "$(git log -1 --format=%B)" = "drv: d

Acked-by: Bo <bo@x>
Signed-off-by: T <t@t>" ] || fail "tidy: $(git log -1 --format=%B)"

# the message being written, Fixes from the list
keys g g T
wait_screen "Add a trailer to the message being written"
keys G k k k Enter
wait_screen "Fixes: a commit (Enter: choose from a list)"
keys Enter
wait_screen "Fixes: which commit?"
keys j Enter
wait_screen "added Fixes: "
id=$(git rev-parse HEAD~1 | cut -c1-12)
[ "$(cat "$(git rev-parse --git-path CARVE_MESSAGE)")" = "
Fixes: $id (\"drv: c\")" ] ||
	fail "draft: $(cat "$(git rev-parse --git-path CARVE_MESSAGE)")"
wait_screen "Fixes: $id"

# Signed-off-by is a person too: someone else typed into the draft, and
# what is not Name <email> is refused
keys T
wait_screen "Add a trailer to the message being written"
keys Enter
wait_screen "Signed-off-by: who?"
keys G Enter
wait_screen "Signed-off-by: Name <email>:"
keys "<@>" Enter
wait_screen "Signed-off-by takes Name <email>, not '<@>'"
close_box
keys T
wait_screen "Add a trailer to the message being written"
keys Enter
wait_screen "Signed-off-by: who?"
keys G Enter
wait_screen "Signed-off-by: Name <email>:"
keys "Cy <cy@x>" Enter
wait_screen "added Signed-off-by: Cy <cy@x>"
[ "$(cat "$(git rev-parse --git-path CARVE_MESSAGE)")" = "
Fixes: $id (\"drv: c\")
Signed-off-by: Cy <cy@x>" ] ||
	fail "draft: $(cat "$(git rev-parse --git-path CARVE_MESSAGE)")"
tui_quit

# a hook's second Change-Id: the Series pane says so on the commit
git commit -q --amend -m "drv: d

Change-Id: I0123456789abcdef0123456789abcdef01234567
Change-Id: Ifedcba9876543210fedcba9876543210fedcba98"
tui_start
tui_focus Series
wait_screen "two Change-Ids (tidying keeps the first)"
tui_quit
