#!/bin/sh
# SPDX-License-Identifier: MIT
# The undo entries of moving lines between commits (fixup-to, move and
# defer). One that completes, also after a stop and continue, adds exactly
# one entry, and undo takes all of it back. One that stops and is aborted,
# is refused (a published commit) or has nothing to do adds none and
# leaves the entries before it as they were, also when an undo at the
# stop took back a step of it.
. "$(dirname "$0")/../lib.sh"
new_repo

i=1; while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
echo x >b.c
commit_all base
git tag v0
edit "l 10" "l 10 P1"; commit_all P1
edit "l 20" "l 20 P2"; edit "l 30" "l 30 P2x"; commit_all P2
edit "l 35" "l 35 P3"; commit_all P3
echo y >b.c
carve stage-file b.c
carve commit -m "b: y" >/dev/null || fail "commit b"
tip=$(git rev-parse HEAD)
undo_moves_log() { git log --format=%s | tr '\n' ' '; }

# undo_kept <list>: no entry added, the ones before as they were
undo_kept() {
	assert_eq "$(carve undo --list)" "$1"
}
# undo_added <list> <what>: exactly one entry added, for what
undo_added() {
	carve undo --list | sed 1d >"$tmp/older"
	assert_eq "$(cat "$tmp/older")" "$1"
	carve undo --list | sed -n 1p | grep -q "  $2" ||
		fail "newest entry not $2: $(carve undo --list)"
}

# fixup-to that stops on a conflict, aborted
edit "l 30 P2x" "l 30 W"
before=$(state)
list=$(carve undo --list)
must_fail carve fixup-to HEAD~3 a.c o30,n30
carve status | grep -q '^FIXUP-TO' || fail "no stop: $(cat "$tmp/must_fail.out")"
undo_kept "$list"
carve abort >/dev/null || fail "abort fixup-to"
assert_eq "$(state)" "$before"
undo_kept "$list"

# refused: the commit is published
edit "l 5" "l 5 W"
before=$(state)
must_fail carve fixup-to v0 a.c o5,n5
grep -q 'is published' "$tmp/must_fail.out" ||
	fail "refusal: $(cat "$tmp/must_fail.out")"
assert_eq "$(state)" "$before"
undo_kept "$list"

# nothing to do: lines the diff does not have
must_fail carve fixup-to HEAD~3 a.c n1
assert_eq "$(state)" "$before"
undo_kept "$list"

# completes: one entry, which takes it all back
carve fixup-to HEAD~3 a.c o5,n5 >/dev/null || fail "fixup-to"
undo_added "$list" "fixup-to "
carve undo >/dev/null || fail "undo fixup-to"
assert_eq "$(state)" "$before"
undo_kept "$list"
edit "l 5 W" "l 5"
edit "l 30 W" "l 30 P2x"
assert_eq "$(git rev-parse HEAD)" "$tip"
[ -z "$(short_status)" ] || fail "status: $(short_status)"

# move that stops on a conflict (P4 changes the line P2 gives up),
# aborted, then continued
edit "l 30 P2x" "l 30 P4"; commit_all P4
tip=$(git rev-parse HEAD)
before=$(state)
list=$(carve undo --list)
must_fail carve move HEAD~3 a.c o30,n30 --out
carve status | grep -q '^MOVE ' || fail "no stop: $(cat "$tmp/must_fail.out")"
undo_kept "$list"
carve abort >/dev/null 2>&1 || fail "abort move"
assert_eq "$(state)" "$before"
undo_kept "$list"
must_fail carve move HEAD~3 a.c o30,n30 --out
awk '!/^(<<<<<<<|=======|>>>>>>>)/ && $0 != "l 30" { print }' a.c >a.tmp &&
	mv a.tmp a.c
git add a.c
# the tree it should make cannot be known: continue stops until --keep,
# and abort then still takes it all back without an entry
must_fail carve continue
carve status | grep -q '^MOVE ' || fail "no stop: $(cat "$tmp/must_fail.out")"
carve abort >/dev/null 2>&1 || fail "abort move after continue"
assert_eq "$(state)" "$before"
undo_kept "$list"
# an undo at that stop takes nothing back: the step of continue alone
# would leave the move half done, and abort takes back all of it
must_fail carve move HEAD~3 a.c o30,n30 --out
awk '!/^(<<<<<<<|=======|>>>>>>>)/ && $0 != "l 30" { print }' a.c >a.tmp &&
	mv a.tmp a.c
git add a.c
must_fail carve continue
must_fail carve undo
grep -q 'abort.* takes all of it back' "$tmp/must_fail.out" ||
	fail "undo inside the move: $(cat "$tmp/must_fail.out")"
carve status | grep -q '^MOVE ' || fail "move ended: $(carve status)"
carve abort >/dev/null 2>&1 || fail "abort move after undo"
assert_eq "$(state)" "$before"
undo_kept "$list"
must_fail carve move HEAD~3 a.c o30,n30 --out
awk '!/^(<<<<<<<|=======|>>>>>>>)/ && $0 != "l 30" { print }' a.c >a.tmp &&
	mv a.tmp a.c
git add a.c
must_fail carve continue
carve continue --keep >/dev/null || fail "continue: $(carve status)"
undo_added "$list" "move "
carve undo >/dev/null || fail "undo move"
assert_eq "$(git rev-parse HEAD)" "$tip"
undo_kept "$list"

# move refused: the commit is published
must_fail carve move v0 a.c n1 --out
grep -q 'is published' "$tmp/must_fail.out" ||
	fail "refusal: $(cat "$tmp/must_fail.out")"
assert_eq "$(state)" "$before"
undo_kept "$list"

# move completes: one entry, which takes it all back
carve move HEAD~2 a.c o35,n35 --into HEAD~3 >/dev/null || fail "move"
undo_added "$list" "move "
carve undo >/dev/null || fail "undo move"
assert_eq "$(state)" "$before"
undo_kept "$list"

# defer that stops for the message of the new commit (EDITOR=true gives
# up), aborted, then continued with a message
GIT_CARVE_TEST_FLAGS=no-fast-move
export GIT_CARVE_TEST_FLAGS
must_fail carve defer HEAD~3 a.c o30,n30
carve status | grep -q '^DEFER' || fail "no stop: $(cat "$tmp/must_fail.out")"
undo_kept "$list"
carve abort >/dev/null || fail "abort defer"
assert_eq "$(state)" "$before"
undo_kept "$list"
must_fail carve defer HEAD~3 a.c o30,n30
printf '#!/bin/sh\necho "drv: l 30" >"$1"\n' >"$tmp/ed"
chmod +x "$tmp/ed"
env GIT_EDITOR="$tmp/ed" "$CARVE_CLI" continue >/dev/null ||
	fail "continue defer: $(carve status)"
assert_eq "$(undo_moves_log)" "P4 b: y P3 drv: l 30 P2 P1 base "
undo_added "$list" "defer "
carve undo >/dev/null || fail "undo defer"
assert_eq "$(state)" "$before"
undo_kept "$list"
unset GIT_CARVE_TEST_FLAGS

# defer refused: all of a commit, nothing would be left of it
must_fail carve defer HEAD~4 a.c o10,n10
grep -q 'nothing would be left' "$tmp/must_fail.out" ||
	fail "refusal: $(cat "$tmp/must_fail.out")"
assert_eq "$(state)" "$before"
undo_kept "$list"

# defer completes: one entry, which takes it all back
carve defer HEAD~3 a.c o20,n20 -m "drv: l 20" >/dev/null || fail "defer"
undo_added "$list" "defer "
carve undo >/dev/null || fail "undo defer"
assert_eq "$(state)" "$before"
undo_kept "$list"
exit 0
