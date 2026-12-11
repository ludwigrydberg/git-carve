#!/bin/sh
# SPDX-License-Identifier: MIT
# A conflict resolved by hand to another tree than the operation makes.
# fixup-to, defer and move stop with the state kept and name the files.
# abort goes back to the series before, and continue again keeps the
# result. A resolution to the right tree goes through as before.
. "$(dirname "$0")/../lib.sh"
new_repo

# P2 changes line 20 (and line 2) and P3 changes line 20 again
i=1; while [ $i -le 30 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
edit "l 10" "l 10 P1"; commit_all P1
edit "l 2" "l 2 P2"; edit "l 20" "l 20 P2"; commit_all P2
edit "l 20 P2" "l 20 P3"; edit "l 21" "l 21 P3"; commit_all P3
tip=$(git rev-parse HEAD)
# the resolution: the lines of $1 between the markers (ours or theirs) and
# a line of $2 changed on top, so that the tree is not what it should be
resolve() {
	awk -v keep="$1" '
		/^<<<<<<</ { side = "ours"; next }
		/^=======/ { side = "theirs"; next }
		/^>>>>>>>/ { side = ""; next }
		side == "" || side == keep { print }' a.c >a.tmp &&
		mv a.tmp a.c
	[ -z "$2" ] || edit "$2" "$2 wrong"
	git add a.c
}
wrong_tree() {
	grep -q "after your conflict resolution the series differs from what it should make in a.c" \
		"$tmp/must_fail.out" ||
		fail "$1: no stop: $(cat "$tmp/must_fail.out")"
	[ -d .git/carve ] || fail "$1: the state went"
}

# --- fixup-to: a change of P2's line, which P3 changes again -------------
edit "l 20 P3" "l 20 P2 fixed"
must_fail carve fixup-to HEAD~1 a.c "o20,n20"
grep -q 'conflicted file' "$tmp/must_fail.out" ||
	fail "fixup-to: no conflict: $(cat "$tmp/must_fail.out")"
resolve ours "l 5"
must_fail carve continue
wrong_tree fixup-to
carve status | grep -q '^FIXUP-TO' || fail "fixup-to: status $(carve status)"
# abort goes back to the series before, with the change in the work tree
carve abort >/dev/null || fail "fixup-to: abort"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "fixup-to: abort HEAD"
grep -q '^l 20 P2 fixed$' a.c || fail "fixup-to: abort lost the change"
[ -d .git/carve ] && fail "fixup-to: state left after abort"

# and continue again keeps it, only this HEAD
must_fail carve fixup-to HEAD~1 a.c "o20,n20"
resolve ours "l 5"
must_fail carve continue
wrong_tree "fixup-to again"
kept=$(git rev-parse HEAD)
carve continue >"$tmp/out" 2>&1 || fail "fixup-to: keep: $(cat "$tmp/out")"
grep -q 'kept as you chose' "$tmp/out" || fail "fixup-to: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$kept" ] || fail "fixup-to: kept HEAD moved"
git show HEAD:a.c | grep -q '^l 5 wrong$' ||
	fail "fixup-to: the resolution went"
[ -d .git/carve ] && fail "fixup-to: state left after keep"
git reset -q --hard "$tip"

# --- defer: P2's line after P3, which changes it -------------------------
must_fail carve defer HEAD~1 a.c "o20,n20" --after HEAD -m "P2 later"
grep -q 'conflict' "$tmp/must_fail.out" ||
	fail "defer: no conflict: $(cat "$tmp/must_fail.out")"
while [ -d .git/carve ] && git diff --name-only --diff-filter=U | grep -q .; do
	resolve theirs "l 6"
	carve continue >"$tmp/must_fail.out" 2>&1 && break
done
wrong_tree defer
carve abort >/dev/null || fail "defer: abort"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "defer: abort HEAD"
[ -z "$(short_status)" ] || fail "defer: abort status $(short_status)"
[ -d .git/carve ] && fail "defer: state left after abort"

# --- move: a drop of Q1's line, next to the one Q2 changes ---------------
# the merge of Q2 conflicts, and the tip must be the old one without it.
# Q3 takes Q2's line back, so that the tip has the lines around it.
i=1; while [ $i -le 30 ]; do echo "m $i"; i=$((i + 1)); done >b.c
commit_all b
edit "m 2" "m 2 Q1" b.c; edit "m 20" "m 20 Q1" b.c; commit_all Q1
edit "m 21" "m 21 Q2" b.c; commit_all Q2
edit "m 21 Q2" "m 21" b.c; commit_all Q3
tip=$(git rev-parse HEAD)
must_fail carve drop HEAD~2 b.c "o20,n20"
grep -q 'conflicts' "$tmp/must_fail.out" ||
	fail "move: no conflict: $(cat "$tmp/must_fail.out")"
awk '!/^(<<<<<<<|=======|>>>>>>>)/ && $0 != "m 20" && $0 != "m 21"' b.c \
	>b.tmp && mv b.tmp b.c
git add b.c
must_fail carve continue
grep -q "after your conflict resolution the series differs from what it should make in b.c" \
	"$tmp/must_fail.out" || fail "move: no stop: $(cat "$tmp/must_fail.out")"
carve status | grep -q '^MOVE' || fail "move: status $(carve status)"
carve abort >/dev/null || fail "move: abort"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "move: abort HEAD"
[ -z "$(short_status)" ] || fail "move: abort status $(short_status)"
[ -d .git/carve ] && fail "move: state left after abort"
# resolved right it goes through
must_fail carve drop HEAD~2 b.c "o20,n20"
awk '!/^(<<<<<<<|=======|>>>>>>>)/ && $0 != "m 20 Q1" && $0 != "m 21"' b.c \
	>b.tmp && mv b.tmp b.c
git add b.c
# and Q3 after it, which takes m 21 back
must_fail carve continue
awk '!/^(<<<<<<<|=======|>>>>>>>)/ && $0 != "m 20 Q1" && $0 != "m 21 Q2"' \
	b.c >b.tmp && mv b.tmp b.c
git add b.c
carve continue >"$tmp/out" 2>&1 || fail "move: right: $(cat "$tmp/out")"
grep -q '^m 20 Q1$' b.c && fail "move: the line stayed: $(cat b.c)"
[ "$(git log -1 --format=%s)" = Q3 ] || fail "move: $(git log --format=%s)"
exit 0
