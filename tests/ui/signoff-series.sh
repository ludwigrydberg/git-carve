#!/bin/sh
# SPDX-License-Identifier: MIT
# The Series pane marks with ! a commit of the series without your
# Signed-off-by, or with something wrong in its trailers, and the status
# line says what. Commits under the series are not marked, and a missing
# Signed-off-by only where another commit has yours or carve.signoff is
# set. gt signs off the commit under the cursor, or the marked ones, never
# a guess at more, after a question that names it and says how many
# commits get new ids. Its mark goes, and u takes it back.
# matrix: M37
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

echo base >a.c
commit_all base
git commit -q --allow-empty -m "old: not mine"
git branch -q up
git branch -q --set-upstream-to=up
echo b >>a.c
git commit -q -a -s -m "drv: signed"
echo c >>a.c
git commit -q -a -m "drv: not signed"
echo d >>a.c
git commit -q -a -F - <<'MSG'
drv: co-developed

Co-developed-by: C <c@c>
Signed-off-by: T <t@t>
MSG
tip=$(git rev-parse HEAD)

tui_start
wait_screen "work tree"
screen | grep -q -E '^x.!HEAD +[0-9a-f]+ drv: co-dev' ||
	fail "co-developed not marked: $(screen)"
screen | grep -q -E '^x !?~1 +[0-9a-f]+ drv: not' ||
	fail "no row for not signed: $(screen)"
screen | grep -q -E '^x !~1 +[0-9a-f]+ drv: not' ||
	fail "not signed not marked: $(screen)"
screen | grep -q -E '^x  ~2 +[0-9a-f]+ drv: signed' ||
	fail "signed marked: $(screen)"
keys J
wait_screen "no Signed-off-by of yours"
keys K
wait_screen "Co-developed-by without its Signed-off-by after it"
# under the series, loaded as the cursor gets there
keys 1 j j j
wait_screen "old: not mine"
screen | grep -q -E '^x. ~3 +[0-9a-f]+ \(up\) old: no' ||
	fail "a commit under the series marked: $(screen)"

# under the series: not one gt signs off
keys gt
wait_screen "or with commits marked (m)"
close_box
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "gt under the series"
# on ~1: the question names it, n changes nothing
keys k k
wait_screen "Commit ~1"
keys gt
wait_screen 'drv: not signed"? 2 commits get new ids [y/N]'
keys n
wait_screen "nothing rewritten"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "n rewrote"
keys gt
answer_rewrite
wait_screen "signed off 1 commit"
# only ~1 signed off, the Co-developed-by stays for you to fix
screen | grep -q -E '^x !~1 ' && fail "~1 still marked: $(screen)"
screen | grep -q -E '^x !HEAD ' || fail "HEAD not marked: $(screen)"
[ "$(git log -1 --format=%B HEAD~1)" = "drv: not signed

Signed-off-by: T <t@t>" ] || fail "message: $(git log -1 --format=%B HEAD~1)"
[ "$(git rev-parse HEAD~2)" = "$(git rev-parse "$tip~2")" ] ||
	fail "~2 rewritten"
# on the work tree row with nothing marked it says how
keys g g
wait_screen "Series: work tree"
keys gt
wait_screen "or with commits marked (m)"
close_box
keys u
wait_screen "undid signoff"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "undo: not the old tip"
tui_quit

# a series that never signs off is not marked, unless carve.signoff asks
git checkout -q -b plain up
git branch -q --set-upstream-to=up
echo p >>a.c
git commit -q -a -m "drv: plain"
tui_start
wait_screen "drv: plain"
screen | grep -q -E '^x.!' && fail "a series without sign-offs marked: $(screen)"
tui_quit
git config carve.signoff true
tui_start
wait_screen "drv: plain"
screen | grep -q -E '^x.!HEAD +[0-9a-f]+ drv: plain' ||
	fail "carve.signoff: not marked: $(screen)"
# gt on HEAD asks too, as it is not an amend
plain=$(git rev-parse HEAD)
keys gt
wait_screen 'drv: plain"? 1 commit gets a new id [y/N]'
keys n
wait_screen "nothing rewritten"
[ "$(git rev-parse HEAD)" = "$plain" ] || fail "gt on HEAD without a yes"
keys gt
answer_rewrite
wait_screen "signed off 1 commit"
tui_quit
