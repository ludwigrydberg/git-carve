#!/bin/sh
# SPDX-License-Identifier: MIT
# Commits squashed into an older one. One folds into the commit below,
# several go into any older one, and the commits between are replayed in
# order. The tip keeps its tree, the target its author and date, and its
# message, all the messages (--squash) or a new one. One undo entry takes
# it back, and your own change stays. A commit not newer than the target
# or not in the series is refused. A commit between that touches the same
# lines stops at a conflict, which continues or aborts. git-carve-serve
# does the same, and squash-into-plan gives all the messages joined.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

i=1
while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
echo s >s.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
env GIT_AUTHOR_NAME=Ann GIT_AUTHOR_DATE='2021-03-03T03:00:00Z' \
	sh -c 'sed "s/^l 10$/l 10 A/" a.c >x && mv x a.c && git commit -qam "A: one

Body of A."'
edit "l 20" "l 20 B"
commit_all "B: two"
edit "l 30" "l 30 C"
commit_all "C: three"
edit "l 35" "l 35 D"
commit_all "D: four"
tip=$(git rev-parse HEAD)
tree=$(tree_of HEAD)
echo mine >>s.c

# one into the commit below: C into B, B keeps its message
carve squash-into HEAD~2 HEAD~1 >"$tmp/out" || fail "fold: $(cat "$tmp/out")"
grep -q "squashed 1 commit into .* B: two" "$tmp/out" || fail "fold: $(cat "$tmp/out")"
[ "$(series_subjects)" = "D: four|B: two|A: one|" ] || fail "fold: $(series_subjects)"
[ "$(tree_of HEAD)" = "$tree" ] || fail "fold: the tip changed"
git show HEAD~1 | grep -q '^+l 30 C$' || fail "fold: C not in B"
[ "$(tail -n 1 s.c)" = mine ] || fail "fold: your change lost"
carve undo >/dev/null || fail "undo"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "undo: $(series_subjects)"

# two into an older one, given in any order, with all the messages
carve squash-into --squash HEAD~3 HEAD HEAD~2 >/dev/null || fail "--squash"
[ "$(series_subjects)" = "C: three|A: one|" ] || fail "--squash: $(series_subjects)"
[ "$(tree_of HEAD)" = "$tree" ] || fail "--squash: the tip changed"
git log -1 --format=%B HEAD~1 >"$tmp/msg"
[ "$(grep -v '^$' "$tmp/msg" | tr '\n' '|')" = "A: one|Body of A.|B: two|D: four|" ] ||
	fail "--squash: $(cat "$tmp/msg")"
# 2021-03-03T03:00:00Z as seconds (git 2.43 writes Z as +00:00)
[ "$(git log -1 --format='%an %at' HEAD~1)" = "Ann 1614740400" ] ||
	fail "--squash: the author changed"
git reset -q --hard "$tip"
echo mine >>s.c

# a message of its own
carve squash-into -m "A: one and four" HEAD~3 HEAD >/dev/null || fail "-m"
[ "$(git log -1 --format=%B HEAD~2)" = "A: one and four" ] ||
	fail "-m: $(git log -1 --format=%B HEAD~2)"
git reset -q --hard "$tip"

# refused, with nothing changed
must_fail carve squash-into HEAD HEAD~1
grep -q "not newer" "$tmp/must_fail.out" || fail "older: $(cat "$tmp/must_fail.out")"
must_fail carve squash-into up HEAD
grep -q "not a commit of the series" "$tmp/must_fail.out" ||
	fail "outside: $(cat "$tmp/must_fail.out")"
must_fail carve squash-into --squash -m x HEAD~1 HEAD
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "refused: HEAD moved"

# git-carve-serve: all the messages, then the squash with a new message
serve_one "{\"op\":\"squash-into-plan\",\"target\":\"$(git rev-parse HEAD~3)\",\"commits\":[\"$tip\"]}"
has 1 '"message":"A: one\n\nBody of A.\n\nD: four\n'
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "plan: HEAD moved"
serve_one "{\"op\":\"squash-into\",\"target\":\"$(git rev-parse HEAD~3)\",\"commits\":[\"$tip\"],\"message\":\"A and D\"}"
has 1 '"ok":true'
has 1 'squashed 1 commit into'
[ "$(series_subjects)" = "C: three|B: two|A and D|" ] || fail "serve: $(series_subjects)"
git reset -q --hard "$tip"

# E changes the line of D, a commit between: squashed into C it stops at
# a conflict, abort puts all back and continue goes on
edit "l 35 D" "l 35 E"
commit_all "E: five"
tip2=$(git rev-parse HEAD)
must_fail carve squash-into HEAD~2 HEAD
carve status | grep -q '^SQUASH' || fail "status: $(carve status)"
carve abort >/dev/null || fail "abort"
[ "$(git rev-parse HEAD)" = "$tip2" ] || fail "abort: $(series_subjects)"
[ "$(git show HEAD:a.c)" = "$(cat a.c)" ] || fail "abort: a.c"

# again, resolved each time as E has it, for the same tree in the end
must_fail carve squash-into HEAD~2 HEAD
_n=3
until git show "$tip2:a.c" >a.c && git add a.c &&
	carve continue >/dev/null 2>&1; do
	_n=$((_n - 1))
	[ "$_n" -gt 0 ] || fail "continue: $(carve status)"
done
carve status | grep -q "nothing in progress" || fail "still in progress"
[ "$(tree_of HEAD)" = "$(tree_of "$tip2")" ] || fail "continue: the tip changed"
# (D has nothing left to change then, and git drops it)
[ "$(series_subjects)" = "C: three|B: two|A: one|" ] || fail "continue: $(series_subjects)"
exit 0
