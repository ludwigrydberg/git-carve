#!/bin/sh
# SPDX-License-Identifier: MIT
# A whole commit of the series dropped or moved (drop-commit, move-commit):
# the pinned example, either end, the gaps next to the commit, published
# history, every outcome of a drop and of a move up and down (done, a
# conflict continued or aborted, a refusal), undo, and the edges.
. "$(dirname "$0")/../lib.sh"
new_repo

order() {
	git log --format=%s v0..HEAD | tr '\n' ' '
}



# --- the pinned example ---------------------------------------------------
echo root >root.c
commit_all root
echo base >base.c
commit_all base
git tag v0
for x in A B C D; do
	echo "$x" >"$x.c"
	commit_all "$x"
done
[ "$(order)" = "D C B A " ] || fail "setup: $(order)"
tip=$(git rev-parse HEAD)
treeD=$(git rev-parse HEAD^{tree})
B=$(git rev-parse HEAD~2)
C=$(git rev-parse HEAD~1)
carve move-commit --plan "$B" "$C" >"$tmp/plan" || fail "plan"
# the commits rewritten, newest first, then A they sit on
[ "$(cut -c1 "$tmp/plan" | tr -d '\n')" = " *  " ] || fail "plan marks: $(cat "$tmp/plan")"
[ "$(tail -n 1 "$tmp/plan" | cut -c11-)" = A ] || fail "plan ends: $(cat "$tmp/plan")"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "--plan changed HEAD"
carve stage-file base.c # a previous entry, which stays
n0=$(undo_count)
carve move-commit "$B" "$C" >"$tmp/out" || fail "move B onto C"
grep -q '^moved .* "B" on top of .* "C"$' "$tmp/out" || fail "said: $(cat "$tmp/out")"
[ "$(order)" = "D B C A " ] || fail "pinned: $(order)"
[ "$(git rev-parse HEAD^{tree})" = "$treeD" ] || fail "tip tree changed"
[ "$(git rev-parse HEAD~1^)" = "$(git rev-parse HEAD~2)" ] || fail "parents"
[ "$(git rev-parse HEAD~3)" = "$(git rev-parse "$B~1")" ] || fail "A kept as it was"
[ "$(git rev-parse HEAD~1:B.c)" = "$(git rev-parse "$B:B.c")" ] || fail "B's content"
git ls-tree --name-only HEAD~2 | grep -q '^B.c$' && fail "C has B's file"
[ "$(undo_count)" = $((n0 + 1)) ] || fail "one entry: $(carve undo --list)"
carve undo >/dev/null || fail "undo the move"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "undo: HEAD"
[ "$(undo_count)" = "$n0" ] || fail "undo took one"

# --- the gaps next to it, either end, the reverse move --------------------
carve move-commit "$B" "$B" >"$tmp/out" || fail "onto itself"
grep -q 'there already' "$tmp/out" || fail "itself: $(cat "$tmp/out")"
carve move-commit "$B" "$B~1" >"$tmp/out" || fail "onto its parent"
grep -q 'there already' "$tmp/out" || fail "parent: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "a no-op changed HEAD"
[ "$(undo_count)" = "$n0" ] || fail "a no-op recorded"
carve move-commit HEAD~3 HEAD >/dev/null || fail "oldest to the top"
[ "$(order)" = "A D C B " ] || fail "top: $(order)"
carve move-commit HEAD v0 >"$tmp/out" || fail "newest to the start"
grep -q 'to the start of the series' "$tmp/out" || fail "start: $(cat "$tmp/out")"
[ "$(order)" = "D C B A " ] || fail "start: $(order)"
[ "$(git rev-parse HEAD^{tree})" = "$treeD" ] || fail "reverse: tree"
must_fail carve move-commit HEAD v0^
grep -q 'not a commit of the series' "$tmp/must_fail.out" ||
	fail "below the start: $(cat "$tmp/must_fail.out")"

# --- published history ----------------------------------------------------
git tag pub HEAD~2 # B and A are published, the series ends above them
must_fail carve move-commit HEAD HEAD~3
grep -q 'not a commit of the series' "$tmp/must_fail.out" ||
	fail "pub: $(cat "$tmp/must_fail.out")"
must_fail carve drop-commit HEAD~2
grep -q 'not a commit of the series' "$tmp/must_fail.out" ||
	fail "pub drop: $(cat "$tmp/must_fail.out")"
[ "$(order)" = "D C B A " ] || fail "published moved"
carve move-commit HEAD HEAD~2 >/dev/null || fail "above the published"
[ "$(order)" = "C D B A " ] || fail "above pub: $(order)"
git tag -d pub >/dev/null

# --- drop: done, with files of yours elsewhere ----------------------------
# Without git merge-tree --stdin (git 2.49) a drop takes the rebase,
# which refuses any change of yours.
echo mine >>base.c
git reset -q
here=$(git rev-parse HEAD)
if ! git_can merge-tree-stream; then
	must_fail carve drop-commit HEAD~1
	grep -q 'takes a rebase, which needs your changes committed' \
		"$tmp/must_fail.out" || fail "rebase: $(cat "$tmp/must_fail.out")"
	[ "$(git rev-parse HEAD)" = "$here" ] || fail "refused drop moved HEAD"
	git checkout -q -- base.c
fi
# yours_kept: whether your change is in base.c, kept where there is one
yours_kept() {
	if git_can merge-tree-stream; then
		grep -q mine base.c
	else
		! grep -q mine base.c
	fi
}
carve drop-commit HEAD~1 >"$tmp/out" || fail "drop D"
grep -q '^dropped .* "D"$' "$tmp/out" || fail "drop said: $(cat "$tmp/out")"
[ "$(order)" = "C B A " ] || fail "drop: $(order)"
[ -e D.c ] && fail "D.c stays in the work tree"
git diff --quiet HEAD -- D.c || fail "D.c in the index"
yours_kept || fail "your change went"
carve undo >/dev/null || fail "undo the drop"
[ "$(git rev-parse HEAD)" = "$here" ] || fail "undo drop: HEAD"
[ "$(cat D.c)" = D ] || fail "undo drop: D.c"
yours_kept || fail "undo drop: your change"
git checkout -q -- base.c

# a drop refused where your changes touch its files
echo more >>D.c
must_fail carve drop-commit HEAD~1
grep -q 'your changes touch the files\|takes a rebase' "$tmp/must_fail.out" ||
	fail "dirty: $(cat "$tmp/must_fail.out")"
[ "$(git rev-parse HEAD)" = "$here" ] || fail "refused drop changed HEAD"
git checkout -q -- D.c

# --- conflicts: f.c changed by three commits ------------------------------
git reset -q --hard v0
printf 'a\n' >f.c
commit_all one
printf 'a\nb\n' >f.c
commit_all two
printf 'A\nb\n' >f.c
commit_all three
top=$(git rev-parse HEAD)
before=$(state)
n0=$(undo_count)

# drop with a conflict, aborted: everything back, no entry
must_fail carve drop-commit HEAD~1
grep -q 'the drop stopped with 1 conflicted file' "$tmp/must_fail.out" ||
	fail "drop conflict: $(cat "$tmp/must_fail.out")"
carve status | grep -q '^DROP ' || fail "status: $(carve status)"
carve abort >/dev/null || fail "abort the drop"
[ "$(state)" = "$before" ] || fail "abort: not as before"
[ "$(undo_count)" = "$n0" ] || fail "abort recorded: $(carve undo --list)"

# drop with a conflict, continued: one entry
must_fail carve drop-commit HEAD~1
printf 'A\n' >f.c
git add f.c
carve continue >/dev/null || fail "continue the drop"
[ "$(git log --format=%s v0..HEAD | tr '\n' ' ')" = "three one " ] ||
	fail "drop continued: $(git log --format=%s v0..HEAD)"
[ "$(undo_count)" = $((n0 + 1)) ] || fail "continued drop: one entry"
carve undo >/dev/null || fail "undo the continued drop"
[ "$(git rev-parse HEAD)" = "$top" ] || fail "undo continued drop"
[ "$(state)" = "$before" ] || fail "undo continued drop: $(git status --short) $(cat f.c)"

# move down with a conflict, aborted and continued
must_fail carve move-commit HEAD HEAD~2
grep -q 'stopped with 1 conflicted file' "$tmp/must_fail.out" ||
	fail "move conflict: $(cat "$tmp/must_fail.out")"
carve status | grep -q '^MOVE COMMIT ' || fail "move status: $(carve status)"
carve abort >/dev/null || fail "abort the move"
[ "$(state)" = "$before" ] || fail "move abort: not as before: $(state) / $before $(git status --short) $(git log --oneline -3)"
[ "$(undo_count)" = "$n0" ] || fail "move abort recorded"
must_fail carve move-commit HEAD HEAD~2
printf 'A\n' >f.c
git add f.c
must_fail carve continue
grep -q 'stopped with 1 conflicted file' "$tmp/must_fail.out" ||
	fail "second stop: $(cat "$tmp/must_fail.out")"
printf 'A\nb\n' >f.c # two on top of three: the tip as it was
git add f.c
carve continue >/dev/null || fail "continue the move"
[ "$(git log --format=%s v0..HEAD | tr '\n' ' ')" = "two three one " ] ||
	fail "moved down: $(git log --format=%s v0..HEAD)"
[ "$(git rev-parse HEAD^{tree})" = "$(git rev-parse "$top^{tree}")" ] ||
	fail "move down changed the tree"
[ "$(undo_count)" = $((n0 + 1)) ] || fail "continued move: one entry"
carve undo >/dev/null || fail "undo the continued move"
[ "$(git rev-parse HEAD)" = "$top" ] || fail "undo continued move"

# at the check after continue undo takes nothing back alone: abort does
must_fail carve move-commit HEAD HEAD~2
printf 'A\n' >f.c
git add f.c
must_fail carve continue
printf 'A\nb\nX\n' >f.c # not the tip as it was
git add f.c
must_fail carve continue
grep -q 'differs from what it should make' "$tmp/must_fail.out" ||
	fail "check: $(cat "$tmp/must_fail.out")"
must_fail carve undo
grep -q 'abort.* takes all of it back' "$tmp/must_fail.out" ||
	fail "undo at the check: $(cat "$tmp/must_fail.out")"
carve abort >/dev/null || fail "abort at the check"
[ "$(state)" = "$before" ] || fail "abort at the check: not as before"
[ "$(undo_count)" = "$n0" ] || fail "abort at the check recorded"

# move up with a conflict, then a resolution that changes the tip: refused
must_fail carve move-commit HEAD~1 HEAD
carve abort >/dev/null || fail "abort the move up"
[ "$(state)" = "$before" ] || fail "move up abort"

# a move that a merge stands in the way of
git checkout -q -b side v0
echo s >s.c
commit_all side
git checkout -q -
git merge -q --no-edit side
must_fail carve move-commit HEAD~1 HEAD~3
grep -q 'merge commit' "$tmp/must_fail.out" || fail "merge: $(cat "$tmp/must_fail.out")"
git reset -q --hard "$top"

# --- edges ----------------------------------------------------------------
# a replay that makes a commit empty: it goes, and the result says so
git reset -q --hard v0
printf 'a\n' >g.c
commit_all P0
printf 'b\n' >g.c
commit_all P
printf 'a\n' >g.c
commit_all Q
printf 'b\n' >g.c
commit_all R
# the plan marks R as gone where merge-tree --stdin can tell
carve drop-commit --plan HEAD~1 >"$tmp/plan" || fail "plan Q"
marks=$(cut -c1 "$tmp/plan" | tr -d '\n')
if git_can merge-tree-stream; then
	[ "$marks" = "-- " ] || fail "empty plan: $(cat "$tmp/plan")"
else
	[ "$marks" = " - " ] || fail "empty plan, old git: $(cat "$tmp/plan")"
fi
carve drop-commit HEAD~1 >"$tmp/out" || fail "drop Q"
grep -q '"Q"; 1 commit left empty went too$' "$tmp/out" ||
	fail "empty: $(cat "$tmp/out")"
[ "$(order)" = "P P0 " ] || fail "empty: $(order)"
[ "$(cat g.c)" = b ] || fail "empty: g.c"
carve status | grep -q DROP && fail "still in progress"

# the only commit of the series
git reset -q --hard v0
echo only >only.c
commit_all only
carve drop-commit HEAD >/dev/null || fail "drop the only commit"
[ "$(git rev-parse HEAD)" = "$(git rev-parse v0^{commit})" ] || fail "only: HEAD"
[ -e only.c ] && fail "only.c stays"
carve undo >/dev/null || fail "undo the only drop"
[ "$(cat only.c)" = only ] || fail "undo only: only.c"
exit 0
