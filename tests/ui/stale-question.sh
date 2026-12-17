#!/bin/sh
# SPDX-License-Identifier: MIT
# A yes holds for the series the screen showed. When a commit from
# elsewhere moves HEAD while the question before a rewrite is open, the
# answer y refuses with nothing done, instead of rewriting commits the
# question never named. Neither y nor n then leaves an undo entry, which
# would take back the commit from elsewhere.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

echo base >a.c
echo x >b.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
echo b >>a.c
git commit -q -a -s -m "drv: signed"
echo c >>a.c
git commit -q -a -m "drv: not signed"
echo d >>a.c
git commit -q -a -s -m "drv: on top"

tui_start
wait_screen "work tree"
# from HEAD, where a clean tree starts
keys j
wait_screen "Series: ~1"
# elsewhere <n>: a commit from elsewhere while the question is open
elsewhere() {
	echo "$1" >>b.c
	git add b.c
	git commit -q -m "drv: elsewhere $1"
	before=$(state)
}
undos=$(undo_count)

# no: nothing done, and no undo entry that would take back the commit
# from elsewhere
keys g t
wait_screen 'drv: not signed"? 2 commits get new ids'
elsewhere 1
keys n
wait_screen "nothing rewritten"
assert_eq "$(state)" "$before"
assert_eq "$(undo_count)" "$undos"

# yes: refused, nothing done, no undo entry
keys F5
wait_screen "drv: elsewhe"
# the row stays, now with the commit after it
keys j
wait_screen "Series: ~2"
keys g t
wait_screen 'drv: not signed"? 3 commits get new ids'
elsewhere 2
keys y
wait_screen "HEAD moved while the question was open: nothing done"
assert_eq "$(state)" "$before"
assert_eq "$(undo_count)" "$undos"
[ "$(git log -1 --format=%B HEAD~3)" = "drv: not signed" ] ||
	fail "signed off: $(git log -1 --format=%B HEAD~3)"
tui_quit
exit 0
