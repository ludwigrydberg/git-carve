#!/bin/sh
# SPDX-License-Identifier: MIT
# The step of a drop applies its lines to the index the rebase has just
# written, without refreshing it first. A file that only looks changed at
# that point (written again with the same content, as a copy or another
# file system leaves it) makes git apply refuse, and then the index is
# refreshed and the lines go in all the same. The drop goes through the
# rebase here, as it does with git before 2.44 or after a conflict.
. "$(dirname "$0")/../lib.sh"
new_repo

i=1
while [ $i -le 20 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
edit "l 5" "l 5 A"
edit "l 15" "l 15 A"
commit_all "A: one"
echo b >b.c
commit_all "B: two"
tip=$(git rev-parse HEAD)

# at the step a.c is written again, the same content in a new file
pause_at move:step
(GIT_CARVE_PAUSE=$PAUSE GIT_CARVE_TEST_FLAGS=no-fast-move &&
	export GIT_CARVE_PAUSE GIT_CARVE_TEST_FLAGS &&
	carve drop HEAD~1 a.c o5,n5) >"$tmp/out" 2>&1 &
pid=$!
pause_reached $pid
cp a.c "$tmp/a" && rm a.c && cp "$tmp/a" a.c
pause_release
wait $pid || fail "drop: $(cat "$tmp/out")"
[ "$(git log --format=%s up..HEAD | tr '\n' '|')" = "B: two|A: one|" ] ||
	fail "series: $(git log --oneline up..HEAD)"
git show HEAD~1 | grep -q '^+l 5 A$' && fail "l 5 A still in A"
git show HEAD~1 | grep -q '^+l 15 A$' || fail "l 15 A gone from A"
[ "$(git rev-parse HEAD)" != "$tip" ] || fail "nothing changed"
[ -z "$(git status --porcelain --untracked-files=no)" ] ||
	fail "status: $(git status --porcelain)"
exit 0
