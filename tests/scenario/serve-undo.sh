#!/bin/sh
# SPDX-License-Identifier: MIT
# Undo writes a file only while it is as the entry left it, and keeps its
# entry and puts everything back when a step fails: a save of another
# program right before a file is written, a file that became a directory,
# and a ref update that fails after another git staged the same path.
# The entry of a discard holds what the discard wrote, so a save and a
# stage of others right after it make undo refuse.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo
GIT_EDITOR=false EDITOR=false
export GIT_EDITOR EDITOR

printf '1\n' >a
printf '1\n' >b
commit_all "drv: base"
undo_count() { carve undo --list | wc -l | tr -d ' '; }
# paused_carve_undo <point>: carve undo, stopped at point
paused_carve_undo() {
	pause_at "$1"
	GIT_CARVE_PAUSE="$PAUSE" carve undo >"$tmp/undo" 2>&1 &
	pid=$!
	pause_reached $pid
}
undo_refused() {
	pause_release
	wait $pid && fail "undo went through: $(cat "$tmp/undo")"
	[ "$(undo_count)" = "$n" ] || fail "the entry is gone"
}

# a saved right before undo writes it: refused, the save kept
printf '1\nA\n' >a
serve_one '{"op":"discard-file","paths":["a"]}'
grep -qF '"ok":true' "$tmp/out" || fail "discard: $(cat "$tmp/out")"
n=$(undo_count)
paused_carve_undo undo:file
printf 'saved\n' >a
undo_refused
grep -qF 'a has changed since' "$tmp/undo" || fail "why: $(cat "$tmp/undo")"
[ "$(cat a)" = saved ] || fail "the save of a lost: $(cat a)"
printf '1\n' >a

# b a directory when undo reaches it: a goes back to as it was
printf '1\nA\n' >a
printf '1\nB\n' >b
serve_one '{"op":"discard-file","paths":["a","b"]}'
grep -qF '"ok":true' "$tmp/out" || fail "discard of two: $(cat "$tmp/out")"
n=$(undo_count)
paused_carve_undo undo:file
pause_release
pause_reached $pid
rm b
mkdir b
undo_refused
[ "$(cat a)" = 1 ] || fail "a not put back: $(cat a)"
[ -d b ] || fail "b is no longer a directory"
rmdir b
git checkout -q -- b
carve undo >/dev/null || fail "undo once b is back"
[ "$(cat a)" = "$(printf '1\nA')" ] || fail "undo of a: $(cat a)"
[ "$(cat b)" = "$(printf '1\nB')" ] || fail "undo of b: $(cat b)"
git checkout -q -- a b

# another git stages a while undo's ref update fails: its stage stays
printf '1\nA\n' >a
serve_one '{"op":"stage","paths":["a"],"sels":[""]}'
grep -qF '"ok":true' "$tmp/out" || fail "stage: $(cat "$tmp/out")"
n=$(undo_count)
ref=$(git for-each-ref --format='%(refname)' refs/worktree/carve/undo/ | tail -n 1)
paused_carve_undo undo:refs
printf '1\nA\nother\n' >a
git add a
other=$(git rev-parse :a)
: >"$(git rev-parse --git-path "$ref").lock"
undo_refused
rm "$(git rev-parse --git-path "$ref").lock"
[ "$(git rev-parse :a)" = "$other" ] || fail "the stage of the other git lost"

# a saved and b staged right after the discard, before its entry
git reset -q
git checkout -q -- a b
printf '1\nA\n' >a
printf '1\nB\n' >b
pause_at undo:record
echo '{"op":"discard-file","paths":["a"]}' |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'saved\n' >a
git add b
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":true' "$tmp/out" || fail "discard: $(cat "$tmp/out")"
must_fail carve undo
[ "$(cat a)" = saved ] || fail "undo overwrote the save of a: $(cat a)"
[ "$(staged_names)" = "b " ] || fail "undo unstaged b: $(staged_names)"

# a saved again while undo of its discard fails at the refs: kept
git reset -q
git checkout -q -- a b
printf '1\nA\n' >a
serve_one '{"op":"discard-file","paths":["a"]}'
grep -qF '"ok":true' "$tmp/out" || fail "discard: $(cat "$tmp/out")"
n=$(undo_count)
ref=$(git for-each-ref --format='%(refname)' refs/worktree/carve/undo/ | tail -n 1)
paused_carve_undo undo:refs
[ "$(cat a)" = "$(printf '1\nA')" ] || fail "undo did not write a"
printf 'saved again\n' >a
: >"$(git rev-parse --git-path "$ref").lock"
undo_refused
rm "$(git rev-parse --git-path "$ref").lock"
[ "$(cat a)" = "saved again" ] || fail "the failed undo took back the save: $(cat a)"
exit 0
