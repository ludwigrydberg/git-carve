#!/bin/sh
# SPDX-License-Identifier: MIT
# Another program acts while a move is stopped at a conflict. A reset or a
# skipped commit can leave a commit out: continue says so, from the CLI
# and from git-carve-serve, and undo brings the series back. A rebase
# aborted by hand leaves the series as it was: continue rolls back with
# your files as they were. A branch checked out meanwhile is left alone.
# Your own work tree change stays in every case.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

i=1
while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
echo s >s.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
edit "l 10" "l 10 P1"
commit_all P1
edit "l 20" "l 20 P2"
edit "l 30" "l 30 P2x"
commit_all P2
edit "l 35" "l 35 P3"
commit_all P3
# P4 changes the line P2 gives up, so the move stops there, and the tree
# it should make cannot be known: continue stops until it is kept
edit "l 30 P2x" "l 30 P4"
commit_all P4
tip=$(git rev-parse HEAD)

# stop_at_p4: from the tip, your change to s.c, the move stopped at P4
stop_at_p4() {
	git checkout -q -f main
	git reset -q --hard "$tip"
	echo mine >>s.c
	must_fail carve move HEAD~2 a.c o30,n30 --out
	grep -q conflicts "$tmp/must_fail.out" ||
		fail "$1: no stop: $(cat "$tmp/must_fail.out")"
}
mine() { [ "$(tail -n 1 s.c)" = mine ] || fail "$1: your change to s.c lost"; }

# a reset of another program, then continue: says a commit is gone
stop_at_p4 reset
git reset -q --hard
must_fail carve continue
grep -q 'cannot tell the tree' "$tmp/must_fail.out" ||
	fail "reset: $(cat "$tmp/must_fail.out")"
carve continue --keep >"$tmp/out" 2>&1 || fail "reset: $(cat "$tmp/out")"
grep -q "fewer commits" "$tmp/out" || fail "reset: not said: $(cat "$tmp/out")"
grep -q "git-carve-cli undo" "$tmp/out" || fail "reset: no undo: $(cat "$tmp/out")"
mine reset
carve undo >/dev/null || fail "reset: undo"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "reset: undo did not bring P4 back"

# a skip, then continue from git-carve-serve: the same in its answer
stop_at_p4 skip
git rebase --skip >/dev/null 2>&1
serve_one '{"op":"continue"}'
has 1 'cannot tell the tree'
serve_one '{"op":"continue","yes":true}'
has 1 '"ok":true'
has 1 'fewer commits'
mine skip

# a rebase aborted by hand: the series is as it was
stop_at_p4 "rebase --abort"
git rebase --abort
carve continue >"$tmp/out" 2>&1
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "rebase --abort: HEAD moved"
grep -q "fewer commits" "$tmp/out" && fail "rebase --abort: a commit gone?"
carve status | grep -q "nothing in progress" ||
	fail "rebase --abort: $(carve status)"
mine "rebase --abort"

# a line of yours after the rebase --abort, before continue: it stays,
# with your saved files kept in the snapshot, and so with nothing saved
for saved in yes no; do
	if [ $saved = yes ]; then
		stop_at_p4 "own line"
	else
		git checkout -q -f main
		git reset -q --hard "$tip"
		must_fail carve move HEAD~2 a.c o30,n30 --out
	fi
	git rebase --abort
	# a file the snapshot has, or with nothing saved one the move restores
	if [ $saved = yes ]; then
		echo own >>s.c
		f=s.c
	else
		edit "l 5" own
		f=a.c
	fi
	carve continue >"$tmp/out" 2>&1
	grep -q '^own$' $f || fail "own line $saved: overwritten"
	grep -q 'warning' "$tmp/out" || fail "own line $saved: not said: $(cat "$tmp/out")"
	carve status | grep -q "nothing in progress" ||
		fail "own line $saved: $(carve status)"
	if [ $saved = yes ]; then
		git rev-parse -q --verify refs/worktree/carve/worktree >/dev/null ||
			fail "own line: the saved files went"
		git show refs/worktree/carve/worktree:s.c | grep -q '^mine$' ||
			fail "own line: mine not saved"
		git update-ref -d refs/worktree/carve/worktree
	fi
done

# a branch checked out meanwhile stays, and so does what it points at
stop_at_p4 checkout
git checkout -q -f -b other "$tip"
carve abort >/dev/null 2>&1 || carve continue >/dev/null 2>&1
[ "$(git rev-parse other)" = "$tip" ] || fail "checkout: other moved"
mine checkout
exit 0
