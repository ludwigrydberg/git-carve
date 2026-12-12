#!/bin/sh
# SPDX-License-Identifier: MIT
# A move whose lines conflict with the commit they go into: P2 changed
# the line next to the moved one, which P1 does not have. The move stops
# there, the conflict is resolved and staged, and continue commits the
# step and replays the rest. The tip keeps its tree. Abort instead takes
# all of it back.
. "$(dirname "$0")/../lib.sh"
new_repo

i=1
while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
edit "l 10" "l 10 P1"
commit_all P1
edit "l 20" "l 20 P2"
commit_all P2
edit "l 21" "l 21 P3"
edit "l 35" "l 35 P3"
commit_all P3
tip=$(git rev-parse HEAD)
move_subjects() { git log --format=%s | tr '\n' ' '; }
# with_lines <line>...: a.c as at the base with those lines changed
with_lines() {
	i=1
	while [ $i -le 40 ]; do
		l="l $i"
		for c in "$@"; do
			case $c in "l $i "*) l=$c ;; esac
		done
		echo "$l"
		i=$((i + 1))
	done >a.c
}

for flags in "" no-fast-move; do
	export GIT_CARVE_TEST_FLAGS=$flags
	git reset -q --hard "$tip"
	must_fail carve move HEAD a.c o21,n21 --into HEAD~2
	grep -q 'conflict' "$tmp/must_fail.out" ||
		fail "no stop ($flags): $(cat "$tmp/must_fail.out")"
	carve status | grep -q '^MOVE ' || fail "status ($flags): $(carve status)"
	# P1 with the moved line, without P2's
	with_lines "l 10 P1" "l 21 P3"
	git add a.c
	must_fail carve continue
	grep -q 'later commit conflicts' "$tmp/must_fail.out" ||
		fail "P2 ($flags): $(cat "$tmp/must_fail.out")"
	# P2 next to it
	with_lines "l 10 P1" "l 20 P2" "l 21 P3"
	git add a.c
	carve continue >/dev/null || fail "continue ($flags): $(carve status)"
	carve status 2>&1 | grep -q '^MOVE' && fail "still in progress ($flags)"
	[ "$(move_subjects)" = "P3 P2 P1 base " ] || fail "series ($flags): $(move_subjects)"
	[ "$(git rev-parse HEAD^{tree})" = "$(git rev-parse "$tip^{tree}")" ] ||
		fail "the tip changed ($flags)"
	git show HEAD~2:a.c | grep -q '^l 21 P3$' || fail "not in P1 ($flags)"
	git show HEAD:a.c | grep -q '^l 35 P3$' || fail "P3 lost ($flags)"

	# abort at the same stop
	git reset -q --hard "$tip"
	must_fail carve move HEAD a.c o21,n21 --into HEAD~2
	carve abort >/dev/null || fail "abort ($flags)"
	[ "$(git rev-parse HEAD)" = "$tip" ] || fail "abort ($flags): $(move_subjects)"
	[ -z "$(git status --porcelain)" ] || fail "abort left changes ($flags)"
done
exit 0
