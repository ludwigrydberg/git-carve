#!/bin/sh
# SPDX-License-Identifier: MIT
# trailer adds a trailer of the menu's kinds to the message being written
# or to commits of the branch, in one rewrite that only changes their
# messages and that undo takes back. A Co-developed-by goes right before
# the person's Signed-off-by, or with it at the end. Fixes cites a commit
# as the kernel does. A trailer already there is not added again.
# trailer-people lists the people of the history's trailers, the most
# frequent first.
. "$(dirname "$0")/../lib.sh"
new_repo

printf 'base\n' >base.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
printf 'a\n' >a.c
git add a.c
git commit -q -F - <<'MSG'
drv: add a

Reviewed-by: Ann <ann@x>
Signed-off-by: Bo <bo@x>
MSG
printf 'b\n' >b.c
git add b.c
git commit -q -s -m "drv: add b"
printf 'c\n' >c.c
git add c.c
git commit -q -m "drv: add c

Reviewed-by: Ann <ann@x>"
printf 'dirty\n' >>a.c
tip=$(git rev-parse HEAD)
trees=$(git log --format=%T up..HEAD)

# two commits at once, the one between keeps its id
out=$(carve trailer -v "Cy <cy@x>" Tested-by HEAD HEAD~2) ||
	fail "trailer: $out"
assert_eq "$out" "added to 2 commits: Tested-by: Cy <cy@x>"
assert_eq "$(git log --format=%T up..HEAD)" "$trees"
assert_eq "$(git log -1 --format=%B HEAD~2)" "drv: add a

Reviewed-by: Ann <ann@x>
Signed-off-by: Bo <bo@x>
Tested-by: Cy <cy@x>"
assert_eq "$(git log -1 --format=%B HEAD~1)" "drv: add b

Signed-off-by: T <t@t>"
assert_eq "$(cat a.c)" "a
dirty"
# there already
out=$(carve trailer -v "Cy <cy@x>" Tested-by HEAD) || fail "again: $out"
assert_eq "$out" "the commit has it already"
carve undo >/dev/null || fail "undo"
assert_eq "$(git rev-parse HEAD)" "$tip"

# Co-developed-by before the person's Signed-off-by, else both at the end
out=$(carve trailer -v "Bo <bo@x>" co-developed-by HEAD~2 HEAD) ||
	fail "co-developed: $out"
assert_eq "$(git log -1 --format=%B HEAD~2 | sed "/^$/d" | tail -n 3)" "Reviewed-by: Ann <ann@x>
Co-developed-by: Bo <bo@x>
Signed-off-by: Bo <bo@x>"
assert_eq "$(git log -1 --format=%B HEAD | sed "/^$/d" | tail -n 3)" "Reviewed-by: Ann <ann@x>
Co-developed-by: Bo <bo@x>
Signed-off-by: Bo <bo@x>"
carve undo >/dev/null || fail "undo co-developed"

# Fixes and your sign-off on the message being written
carve trailer -v "$(git rev-parse HEAD~1)" --draft Fixes >/dev/null ||
	fail "fixes"
carve trailer --draft Signed-off-by >/dev/null || fail "draft sign-off"
assert_eq "$(cat "$(git rev-parse --git-path CARVE_MESSAGE)")" "
Fixes: $(git rev-parse HEAD~1 | cut -c1-12) (\"drv: add b\")
Signed-off-by: T <t@t>"

# refusals
carve trailer -v "x" Nonsense HEAD 2>"$tmp/err" && fail "an unknown kind"
grep -q "no trailer 'Nonsense'" "$tmp/err" || fail "kind: $(cat "$tmp/err")"
carve trailer Reviewed-by HEAD 2>"$tmp/err" && fail "no value"
grep -q "needs a value" "$tmp/err" || fail "value: $(cat "$tmp/err")"
carve trailer -v "Cy <cy@x>" Acked-by up 2>"$tmp/err" &&
	fail "the root commit"
git branch -q side "$(git commit-tree -p up -m side 'up^{tree}')"
carve trailer -v "Cy <cy@x>" Acked-by side 2>"$tmp/err" &&
	fail "a commit of another branch"
grep -q "not a commit of HEAD's first parents\|not on one line" "$tmp/err" ||
	fail "other branch: $(cat "$tmp/err")"

# the people, Ann twice, then the others by name
assert_eq "$(carve trailer-people)" "Ann <ann@x>
Bo <bo@x>
T <t@t>"
exit 0
