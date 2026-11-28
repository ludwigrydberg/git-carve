#!/bin/sh
# SPDX-License-Identifier: MIT
# A cached fixup-to into an older commit moves exactly the index whose id
# it checked: another git that stages more while the change is put onto
# the target, and
# puts the index back before the hand-off, gets nothing of that into the
# rewritten commits (the fixup is refused, or moves only what was
# checked).
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo
GIT_EDITOR=false EDITOR=false
export GIT_EDITOR EDITOR

printf '1\n2\n3\n' >a
printf 'b0\n' >b
printf 'x0\n' >x
commit_all "drv: base"
git branch -q -f up
git branch -q --set-upstream-to=up
printf '1\n2\n3\nt\n' >a
commit_all "drv: T"
target=$(git rev-parse HEAD)
printf 'b1\n' >b
printf 'x1\n' >x
commit_all "drv: L"
later=$(git rev-parse HEAD)
printf 'b0\n' >b
commit_all "drv: R"
tip_before=$(git rev-parse HEAD)

printf 'A\n2\n3\nt\n' >a
git add a
serve_one '{"op":"diff","all":true,"cached":true}'
id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")

pause_at "fixup:onto+fixup:handoff"
printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}\n' "$target" "$id" |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
# while the change is put onto the target: b of L staged too
cp .git/index "$tmp/index"
git update-index --cacheinfo "100644,$(git rev-parse "$later:b"),b"
pause_release
pause_reached $pid
# before the hand-off: the index as it was
cp "$tmp/index" .git/index
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
# refused, since the index moved, or done with exactly a: never b of L
if grep -qF '"ok":true' "$tmp/out"; then
	[ "$(git show HEAD~2:b)" = b0 ] || fail "b of L got into T: $(git show HEAD~2:b)"
	[ "$(git show HEAD~2:a | head -n 1)" = A ] || fail "a not in T"
	[ "$(git show HEAD~1:b)" = b1 ] || fail "L changed: $(git show HEAD~1:b)"
else
	grep -qF 'changed by another git meanwhile' "$tmp/out" ||
		fail "cached fixup: $(cat "$tmp/out")"
	[ "$(git rev-parse HEAD)" = "$tip_before" ] || fail "HEAD moved on refusal"
	[ "$(staged_names)" = "a " ] || fail "staged: $(staged_names)"
fi

# another git stages b at the hand-off: refused, no undo entry, b stays
git reset -q --hard "$(git rev-parse HEAD)"
git reset -q
printf 'A2\n2\n3\nt\n' >a
git add a
serve_one '{"op":"diff","all":true,"cached":true}'
id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")
target=$(git rev-parse HEAD~2)
head=$(git rev-parse HEAD)
n=$(carve undo --list | wc -l)
pause_at fixup:handoff
printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}\n' "$target" "$id" |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'b9\n' >b
git add b
staged_b=$(git rev-parse :b)
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "HEAD moved"
[ "$(carve undo --list | wc -l)" -eq "$n" ] || fail "the refusal has an undo entry"
[ "$(git rev-parse :b)" = "$staged_b" ] || fail "b not staged as the other git left it"
git reset -q b
git checkout -q -- b

# no private copy of the bound index, and another git stages b while
# the fixup checks: refused, nothing read from the live index, no undo
# entry, b staged as that git left it
pause_at fixup:checking
echo "{\"op\":\"fixup-to\",\"commit\":\"$target\",\"cached\":true,\"expect\":\"$id\"}" |
	GIT_CARVE_TEST_FLAGS=bound-copy-fails GIT_CARVE_PAUSE="$PAUSE" "$SERVE" \
	>"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'b10\n' >b
git add b
staged_b=$(git rev-parse :b)
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF 'cannot copy the index' "$tmp/out" || fail "without the copy: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "HEAD moved without the copy"
[ "$(carve undo --list | wc -l)" -eq "$n" ] || fail "an undo entry without the copy"
[ "$(git rev-parse :b)" = "$staged_b" ] || fail "b not staged as left"
git reset -q b
git checkout -q -- b

# a cached fixup into the older commit that goes through, and another git
# stages b before its undo entry: undo refuses, b stays staged
pause_at undo:record
printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}\n' "$target" "$id" |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'b11\n' >b
git add b
staged_b=$(git rev-parse :b)
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":true' "$tmp/out" || fail "cached fixup: $(cat "$tmp/out")"
must_fail carve undo
[ "$(git rev-parse :b)" = "$staged_b" ] || fail "undo unstaged b"
exit 0
