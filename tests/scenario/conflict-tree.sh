#!/bin/sh
# SPDX-License-Identifier: MIT
# A conflict resolved by hand to another tree than the operation makes.
# fixup-to, defer, squash and move stop with the state kept and name the
# files. abort goes back to the series before, continue again checks again
# and stops again, and only continue --keep keeps the result. A resolution
# to the right tree goes through as before.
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
	# the tree it names is the one that differs in a.c alone
	_want=$(sed -n 's/.*(git diff \([0-9a-f]*\) HEAD shows how).*/\1/p' \
		"$tmp/must_fail.out")
	[ -n "$_want" ] || fail "$1: no tree named: $(cat "$tmp/must_fail.out")"
	[ "$(git diff --name-only "$_want" HEAD)" = a.c ] ||
		fail "$1: $_want differs in: $(git diff --name-only "$_want" HEAD)"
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

# continue again stops again, and only --keep keeps it, only this HEAD
must_fail carve fixup-to HEAD~1 a.c "o20,n20"
resolve ours "l 5"
must_fail carve continue
wrong_tree "fixup-to again"
grep -q "'git-carve-cli continue --keep' keeps it" "$tmp/must_fail.out" ||
	fail "fixup-to: keep not named: $(cat "$tmp/must_fail.out")"
must_fail carve continue
wrong_tree "fixup-to once more"
kept=$(git rev-parse HEAD)
carve continue --keep >"$tmp/out" 2>&1 || fail "fixup-to: keep: $(cat "$tmp/out")"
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
# --keep keeps it
must_fail carve defer HEAD~1 a.c "o20,n20" --after HEAD -m "P2 later"
while [ -d .git/carve ] && git diff --name-only --diff-filter=U | grep -q .; do
	resolve theirs "l 6"
	carve continue >"$tmp/must_fail.out" 2>&1 && break
done
wrong_tree "defer again"
carve continue --keep >"$tmp/out" 2>&1 || fail "defer: keep: $(cat "$tmp/out")"
grep -q 'kept as you chose' "$tmp/out" || fail "defer: $(cat "$tmp/out")"
git show HEAD:a.c | grep -q '^l 6 wrong$' || fail "defer: the resolution went"
[ -d .git/carve ] && fail "defer: state left after keep"
git reset -q --hard "$tip"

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
# --- drop and out: a line next to one that a later commit changes --------
# the tip has another line around it, so the lines alone give its tree, and
# a wrong line outside the conflict stops as one inside it does
i=1; while [ $i -le 30 ]; do echo "k $i"; i=$((i + 1)); done >c.c
commit_all c
edit "k 2" "k 2 R1" c.c; edit "k 20" "k 20 R1" c.c; commit_all R1
edit "k 21" "k 21 R2" c.c; commit_all R2
tip=$(git rev-parse HEAD)
# right_c [wrong]: R1's line gone, R2's line kept, and a line wrong on top
right_c() {
	awk '!/^(<<<<<<<|=======|>>>>>>>)/ && $0 != "k 20 R1" && $0 != "k 21"' \
		c.c >c.tmp && mv c.tmp c.c
	[ -z "$1" ] || edit "$1" "$1 wrong" c.c
	git add c.c
}
for how in drop out; do
	if [ $how = drop ]; then
		must_fail carve drop HEAD~1 c.c "o20,n20"
	else
		must_fail carve move HEAD~1 c.c "o20,n20" --out
	fi
	grep -q 'conflicts' "$tmp/must_fail.out" ||
		fail "$how: no conflict: $(cat "$tmp/must_fail.out")"
	right_c "k 5"
	must_fail carve continue
	grep -q "after your conflict resolution the series differs from what it should make in c.c" \
		"$tmp/must_fail.out" ||
		fail "$how: no stop: $(cat "$tmp/must_fail.out")"
	if [ $how = out ]; then
		carve abort >/dev/null || fail "$how: abort"
		[ "$(git rev-parse HEAD)" = "$tip" ] || fail "$how: abort HEAD"
		[ -d .git/carve ] && fail "$how: state left after abort"
		continue
	fi
	kept=$(git rev-parse HEAD)
	carve continue --keep >"$tmp/out" 2>&1 || fail "drop: keep: $(cat "$tmp/out")"
	grep -q 'kept as you chose' "$tmp/out" || fail "drop: $(cat "$tmp/out")"
	[ "$(git rev-parse HEAD)" = "$kept" ] || fail "drop: kept HEAD moved"
	git show HEAD:c.c | grep -q '^k 5 wrong$' || fail "drop: the resolution went"
	[ -d .git/carve ] && fail "drop: state left after keep"
	git reset -q --hard "$tip"
done
# --keep with nothing that waits keeps nothing
must_fail carve continue --keep
grep -q 'nothing waits to be kept' "$tmp/must_fail.out" ||
	fail "keep without a stop: $(cat "$tmp/must_fail.out")"
# resolved right it goes through
must_fail carve drop HEAD~1 c.c "o20,n20"
right_c
carve continue >"$tmp/out" 2>&1 || fail "drop: right: $(cat "$tmp/out")"
[ "$(git show HEAD:c.c | sed -n '20p;21p' | tr '\n' ' ')" = "k 20 k 21 R2 " ] ||
	fail "drop: right: $(git show HEAD:c.c)"

# --- drop and out of a line that a later commit changes again ------------
# the tree cannot be known: a resolution with a wrong line outside the
# conflict stops, continue stops again, and only --keep keeps it
edit "k 3" "k 3 R3" c.c; edit "k 20" "k 20 R3" c.c; commit_all R3
edit "k 20 R3" "k 20 R4" c.c; commit_all R4
tip=$(git rev-parse HEAD)
for how in drop out; do
	if [ $how = drop ]; then
		must_fail carve drop HEAD~1 c.c "o20,n20"
	else
		must_fail carve move HEAD~1 c.c "o20,n20" --out
	fi
	grep -q 'conflicts' "$tmp/must_fail.out" ||
		fail "unknown $how: no conflict: $(cat "$tmp/must_fail.out")"
	[ -s .git/carve/expect ] && fail "unknown $how: the tree is known"
	awk '!/^(<<<<<<<|=======|>>>>>>>)/ && $0 != "k 20 R3"' c.c >c.tmp &&
		mv c.tmp c.c
	edit "k 5" "k 5 wrong" c.c
	git add c.c
	must_fail carve continue
	grep -q "cannot tell the tree the series should make: check HEAD" \
		"$tmp/must_fail.out" ||
		fail "unknown $how: no stop: $(cat "$tmp/must_fail.out")"
	must_fail carve continue
	grep -q "cannot tell the tree the series should make" "$tmp/must_fail.out" ||
		fail "unknown $how: again: $(cat "$tmp/must_fail.out")"
	if [ $how = out ]; then
		carve abort >/dev/null || fail "unknown out: abort"
		[ "$(git rev-parse HEAD)" = "$tip" ] || fail "unknown out: abort HEAD"
		[ -d .git/carve ] && fail "unknown out: state left after abort"
		continue
	fi
	carve continue --keep >"$tmp/out" 2>&1 ||
		fail "unknown drop: keep: $(cat "$tmp/out")"
	grep -q 'kept as you chose' "$tmp/out" || fail "unknown drop: $(cat "$tmp/out")"
	git show HEAD:c.c | grep -q '^k 5 wrong$' || fail "unknown drop: not kept"
	[ -d .git/carve ] && fail "unknown drop: state left after keep"
	git reset -q --hard "$tip"
done

# --- the tree from the lines alone only where they are once ---------------
# lines that occur again (also overlapping), a hunk that only adds, one
# such hunk among sure ones, and lines that occur again in the commit but
# once in the tip leave the tree not known
# expect_known <yes|no> <what>: after the stop of a drop of R5's lines
expect_known() {
	grep -q 'conflicts' "$tmp/must_fail.out" ||
		fail "$2: no conflict: $(cat "$tmp/must_fail.out")"
	if [ "$1" = yes ]; then
		[ -s .git/carve/expect ] || fail "$2: no tree"
	else
		[ -s .git/carve/expect ] && fail "$2: a tree from a guess"
	fi
	carve abort >/dev/null || fail "$2: abort"
}
i=1; while [ $i -le 30 ]; do echo "u $i"; i=$((i + 1)); done >u.c
edit "u 22" x u.c
commit_all u
ubase=$(git rev-parse HEAD)
# x x x from line 20: R5's two x are at line 20 and at line 21
edit "u 2" "u 2 R5" u.c; edit "u 20" x u.c; edit "u 21" x u.c; commit_all R5
edit "u 19" "u 19 R6" u.c; commit_all R6
must_fail carve drop HEAD~1 u.c "o20-21,n20-21"
expect_known no overlapping
# the same lines once: two hunks, both sure
git reset -q --hard "$ubase"
edit "u 2" "u 2 R5" u.c; edit "u 20" "u 20 R5" u.c; edit "u 21" "u 21 R5" u.c
commit_all R5
edit x "x R6" u.c; commit_all R6
must_fail carve drop HEAD~1 u.c "o20-21,n20-21"
expect_known yes "once"
# a line gone in R5 that its drop adds back: nothing to match
git reset -q --hard "$ubase"
edit "u 2" "u 2 R5" u.c; awk '$0 != "u 20"' u.c >u.tmp && mv u.tmp u.c
commit_all R5
edit "u 21" "u 21 R6" u.c; commit_all R6
must_fail carve drop HEAD~1 u.c "o20"
expect_known no "only adds"
# lines twice in the commit and once in the tip, since a later commit
# took away the ones meant: the one left is another
git reset -q --hard "$ubase"
edit "u 2" "u 2 R5" u.c; edit "u 20" x u.c; commit_all R5
awk 'NR == 19 { print "u 19 R6"; next } NR != 20' u.c >u.tmp && mv u.tmp u.c
commit_all R6
[ "$(grep -c '^x$' u.c)" = 1 ] || fail "R6: not one x left"
must_fail carve drop HEAD~1 u.c "o20,n20"
expect_known no "once in the tip only"
# --- squash: a fixup! of S1 made after S2, which changes the line next to it
i=1; while [ $i -le 30 ]; do echo "s $i"; i=$((i + 1)); done >e.c
commit_all e
base=$(git rev-parse HEAD)
edit "s 2" "s 2 S1" e.c; edit "s 20" "s 20 S1" e.c; commit_all S1
edit "s 21" "s 21 S2" e.c; commit_all S2
edit "s 20 S1" "s 20 S1 fixed" e.c; commit_all "fixup! S1"
tip=$(git rev-parse HEAD)
# squash_wrong: squashed, and every conflict resolved with s 5 wrong
squash_wrong() {
	must_fail carve squash "$base"
	grep -q 'conflict' "$tmp/must_fail.out" ||
		fail "squash: no conflict: $(cat "$tmp/must_fail.out")"
	while [ -d .git/carve ] && git diff --name-only --diff-filter=U | grep -q .; do
		awk '!/^(<<<<<<<|=======|>>>>>>>)/ && $0 != "s 20 S1" && $0 != "s 21"' \
			e.c >e.tmp && mv e.tmp e.c
		grep -q '^s 5 wrong$' e.c || edit "s 5" "s 5 wrong" e.c
		git add e.c
		carve continue >"$tmp/must_fail.out" 2>&1 && break
	done
	grep -q "after your conflict resolution the series differs from what it should make in e.c" \
		"$tmp/must_fail.out" || fail "squash: no stop: $(cat "$tmp/must_fail.out")"
}
squash_wrong
carve abort >/dev/null || fail "squash: abort"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "squash: abort HEAD"
[ -d .git/carve ] && fail "squash: state left after abort"
squash_wrong
carve continue --keep >"$tmp/out" 2>&1 || fail "squash: keep: $(cat "$tmp/out")"
grep -q 'kept as you chose' "$tmp/out" || fail "squash: $(cat "$tmp/out")"
git show HEAD:e.c | grep -q '^s 5 wrong$' || fail "squash: the resolution went"
[ -d .git/carve ] && fail "squash: state left after keep"
git reset -q --hard "$tip"
exit 0
