#!/bin/sh
# SPDX-License-Identifier: MIT
# Lines of any commit of the series, moved without stopping there by hand.
# They go out into the work tree, are dropped, go into an older or a newer
# commit, or into a new commit in a gap, and a commit gets a new message.
# The tip keeps its tree, or loses just the lines, and your own staged and
# unstaged changes stay as they were. A drop of all of a commit is refused
# with everything back. A conflict stops, and continues or aborts. undo
# takes a move back. With edits of your own, a drop or an edit
# reaches your files too. A whole file moves without a selection.
. "$(dirname "$0")/../lib.sh"
new_repo

i=1; while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
edit "l 10" "l 10 P1"; commit_all P1
edit "l 20" "l 20 P2"; edit "l 30" "l 30 P2x"; commit_all P2
edit "l 35" "l 35 P3"; commit_all P3
orig=$(git rev-parse HEAD)
tip=$(tree_of HEAD)
subjects() { git log --format=%s | tr '\n' ' '; }
# into an older commit, P2's l 30 into P1, and the tip stays the same
carve move HEAD~1 a.c o30,n30 --into HEAD~2 >"$tmp/out" || fail "into older"
grep -q '^moved from ' "$tmp/out" || fail "message: $(cat "$tmp/out")"
[ "$(tree_of HEAD)" = "$tip" ] || fail "into older: tip changed"
[ "$(changes HEAD~2)" = "-l 10 +l 10 P1 -l 30 +l 30 P2x " ] ||
	fail "P1: $(changes HEAD~2)"
[ "$(changes HEAD~1)" = "-l 20 +l 20 P2 " ] || fail "P2: $(changes HEAD~1)"
# undo brings the series back as it was
carve undo >/dev/null || fail undo
[ "$(git rev-parse HEAD)" = "$orig" ] || fail "undo: $(subjects)"

# into a later commit
carve move HEAD~1 a.c o30,n30 --into HEAD >/dev/null || fail "into newer"
[ "$(tree_of HEAD)" = "$tip" ] || fail "into newer: tip changed"
[ "$(changes HEAD)" = "-l 30 +l 30 P2x -l 35 +l 35 P3 " ] ||
	fail "P3: $(changes HEAD)"
git reset -q --hard "$orig"

# into a new commit, before P2 and after it
carve move HEAD~1 a.c o30,n30 --new-before HEAD~1 -m "P2a" >/dev/null ||
	fail "new before"
[ "$(subjects)" = "P3 P2 P2a P1 base " ] || fail "new before: $(subjects)"
[ "$(tree_of HEAD)" = "$tip" ] || fail "new before: tip changed"
[ "$(changes HEAD~2)" = "-l 30 +l 30 P2x " ] || fail "P2a: $(changes HEAD~2)"
git reset -q --hard "$orig"
carve move HEAD~1 a.c o30,n30 --new-after HEAD~1 -m "P2b" >/dev/null ||
	fail "new after"
[ "$(subjects)" = "P3 P2b P2 P1 base " ] || fail "new after: $(subjects)"
[ "$(tree_of HEAD)" = "$tip" ] || fail "new after: tip changed"
git reset -q --hard "$orig"

# out, the lines leave the series and wait in the work tree, unstaged, and
# your own changes, staged and not, stay as they were
edit "l 1" "l 1 S"; git add a.c
echo "tail" >>a.c
carve move HEAD~1 a.c o30,n30 --out >/dev/null || fail out
[ "$(changes HEAD~1)" = "-l 20 +l 20 P2 " ] || fail "out: $(changes HEAD~1)"
[ "$(git diff --cached | grep '^[-+]l' | tr '\n' ' ')" = "-l 1 +l 1 S " ] ||
	fail "staged: $(git diff --cached)"
git diff | grep -q '^+l 30 P2x$' || fail "not in the work tree: $(git diff)"
git diff | grep -q '^+tail$' || fail "your edit lost"
git reset -q --hard "$orig"

# drop, gone from the series and the work tree
carve drop HEAD~1 a.c o30,n30 >/dev/null || fail drop
grep -q 'P2x' a.c && fail "dropped line still in the work tree"
[ -z "$(git status --porcelain --untracked-files=no)" ] || fail "drop: dirty"
git reset -q --hard "$orig"

# HEAD straight, without a rebase, also where a rebase of yours stopped
carve move HEAD a.c o35,n35 --new-after HEAD -m x >/dev/null 2>&1 &&
	fail "all of HEAD moved"
carve reword HEAD~2 -m "P1 better" >/dev/null || fail reword
[ "$(subjects)" = "P3 P2 P1 better base " ] || fail "reword: $(subjects)"
[ "$(tree_of HEAD)" = "$tip" ] || fail "reword: tip changed"
git reset -q --hard "$orig"

# a conflict, P4 changes the line P2 gives up, and continue after resolving:
# the tree it should make cannot be known, so it stops until --keep
edit "l 30 P2x" "l 30 P4"; commit_all P4
must_fail carve move HEAD~2 a.c o30,n30 --out
grep -q 'conflicts' "$tmp/must_fail.out" || fail "stop: $(cat "$tmp/must_fail.out")"
carve status | grep -q '^MOVE ' || fail "status: $(carve status)"
awk '!/^(<<<<<<<|=======|>>>>>>>)/ && $0 != "l 30" { print }' a.c >a.tmp &&
	mv a.tmp a.c
git add a.c
must_fail carve continue
grep -q 'cannot tell the tree the series should make' "$tmp/must_fail.out" ||
	fail "continue: $(cat "$tmp/must_fail.out")"
carve continue --keep >/dev/null || fail "continue: $(carve status)"
[ "$(git log -1 --format=%s)" = P4 ] || fail "after continue: $(subjects)"
grep -q '^l 30 P4$' a.c || fail "P4 lost"
carve status 2>&1 | grep -q '^MOVE' && fail "still in progress"
# all the lines of P2 into P1 leave P2 out, through the rebase too
p4=$(git rev-parse HEAD)
for flags in "" no-fast-move; do
	GIT_CARVE_TEST_FLAGS=$flags carve move HEAD~2 a.c o20,n20 \
		--into HEAD~3 >"$tmp/out" 2>&1 ||
		fail "all of P2 ($flags): $(cat "$tmp/out")"
	[ "$(subjects)" = "P4 P3 P1 base " ] ||
		fail "all of P2 ($flags): $(subjects)"
	[ "$(tree_of HEAD)" = "$(tree_of "$p4")" ] ||
		fail "all of P2 ($flags): the tip changed"
	git reset -q --hard "$p4"
done
# and abort takes a move that stops all back: P6 changes line 32 next to
# line 31 of P5, which leaves P5
edit "l 5" "l 5 P5"
edit "l 31" "l 31 P5"
commit_all P5
edit "l 32" "l 32 P6"
commit_all P6
p6=$(git rev-parse HEAD)
must_fail carve move HEAD~1 a.c o31,n31 --out
carve status | grep -q "^MOVE " || fail "no stop: $(cat "$tmp/must_fail.out")"
carve abort >/dev/null 2>&1
[ "$(git rev-parse HEAD)" = "$p6" ] || fail "abort: $(subjects)"
# nothing of the moves left behind in $GIT_DIR/carve
carve move HEAD a.c o20,n20 --into HEAD~1 >/dev/null 2>&1 || :
left=
for f in "$(git rev-parse --git-path carve)"/*; do
	[ -e "$f" ] || continue
	case ${f##*/} in undo*) ;; *) left="$left ${f##*/}" ;; esac
done
[ -z "$left" ] || fail "state left: $left"

# with your own edits elsewhere in the file, drop takes the lines out of
# the series and of your work tree, and edit puts them in both, while your
# edits stay
git reset -q --hard "$orig"
edit "l 1" "l 1 mine"
carve drop HEAD~1 a.c o30,n30 >"$tmp/out" 2>&1 ||
	fail "drop, dirty: $(cat "$tmp/out")"
git show HEAD~1 | grep -q 'P2x' && fail "drop, dirty: still in P2"
grep -q 'P2x' a.c && fail "drop, dirty: the line in the work tree"
grep -q '^l 1 mine$' a.c || fail "drop, dirty: your edit lost"
# all of P1 would leave nothing of it: refused after its amend, and all
# is back with your edit
git reset -q --hard "$orig"
edit "l 1" "l 1 mine"
must_fail carve drop HEAD~2 a.c o10,n10
grep -q 'nothing would be left' "$tmp/must_fail.out" ||
	fail "drop all: $(cat "$tmp/must_fail.out")"
[ "$(git rev-parse HEAD)" = "$orig" ] || fail "drop all: $(subjects)"
grep -q '^l 1 mine$' a.c || fail "drop all: your edit lost"
grep -q '^l 10 P1$' a.c || fail "drop all: the line left the work tree"
carve status | grep -q 'nothing in progress' || fail "drop all: $(carve status)"
git reset -q --hard "$orig"
edit "l 1" "l 1 mine"
printf 'l 30 P2y\n' >"$tmp/new"
carve edit HEAD~1 a.c n30 "$tmp/new" >/dev/null || fail "edit, dirty"
git show HEAD~1:a.c | grep -q '^l 30 P2y$' || fail "edit: the commit"
grep -q '^l 30 P2y$' a.c || fail "edit: the work tree"
grep -q '^l 1 mine$' a.c || fail "edit: your edit lost"

# a whole file out of an older commit (no selection): into the work tree
git reset -q --hard "$orig"
printf 'b\n' >b.c
edit "l 39" "l 39 P5"
git add b.c a.c && git commit -q -m P5
edit "l 2" "l 2 P6"; commit_all P6
carve move HEAD~1 b.c --out >/dev/null || fail "whole file out"
git cat-file -e HEAD~1:b.c 2>/dev/null && fail "b.c still in P5"
git show HEAD~1 | grep -q '^+l 39 P5$' || fail "P5 lost its a.c"
[ "$(cat b.c)" = b ] || fail "b.c not in the work tree"

# Lines that share a hunk with lines that stay, moved to a later place.
# There the lines that stay are as the commit made them, so they must be
# what is around the lines moved (it was the commit's old side).
git reset -q --hard
i=1
while [ $i -le 40 ]; do echo "m $i"; i=$((i + 1)); done >m.c
commit_all "m: base"
git branch -q -f up
edit "m 20" "m 20 Q" m.c
edit "m 25" "m 25 Q" m.c
commit_all Q
edit "m 35" "m 35 R" m.c
commit_all R
mtip=$(tree_of HEAD)
mstart=$(git rev-parse HEAD)
for how in "--new-after HEAD~1 -m moved" "--into HEAD"; do
	git reset -q --hard "$mstart"
	# shellcheck disable=SC2086
	carve move HEAD~1 m.c o20,n20 $how >/dev/null ||
		fail "later, $how: $(carve move HEAD~1 m.c o20,n20 $how 2>&1)"
	[ "$(tree_of HEAD)" = "$mtip" ] || fail "later, $how: the tip changed"
	q=$(git rev-list --reverse up..HEAD | head -n 1)
	[ "$(git log --format=%s -1 "$q")" = Q ] ||
		fail "later, $how: $(git log --oneline up..HEAD)"
	git show "$q" -- m.c | grep -q '^+m 20 Q$' && fail "later, $how: still in Q"
	git show "$q" -- m.c | grep -q '^+m 25 Q$' || fail "later, $how: Q lost 25"
done
exit 0
