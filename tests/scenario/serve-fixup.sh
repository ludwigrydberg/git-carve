#!/bin/sh
# SPDX-License-Identifier: MIT
# fixup-to of lines owns exactly what it staged. Another git that stages
# as it begins keeps its stage when the fixup is refused. One that
# stages at the hand-off to the rebase makes it refuse with nothing done
# but that stage. One that stages while HEAD is amended makes the amend
# go back. Absorb refuses when another git stages as it stages.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo
GIT_EDITOR=false EDITOR=false
export GIT_EDITOR EDITOR

git branch -q up
for f in a b c; do printf '1\n2\n3\n' >$f; done
commit_all "drv: base"
git branch -q --set-upstream-to=up 2>/dev/null || true
printf '1\nTWO\n3\n' >b
commit_all "drv: two"
older=$(git rev-parse HEAD)
printf '1\n2\nTHREE\n' >c
commit_all "drv: three"
head=$(git rev-parse HEAD)
printf 'A\n2\n3\n' >a
printf '1\n2\n3\nc4\n' >c

# fixup_req <commit>: a's first line into commit
fixup_req() {
	printf '{"op":"fixup-to","commit":"%s","paths":["a"],"sels":["o1,n1"]}\n' "$1"
}
# paused_fixup <point> <commit>: the fixup, stopped at point
paused_fixup() {
	pause_at "$1"
	fixup_req "$2" | GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
	pid=$!
	pause_reached $pid
}
fixup_refused() {
	pause_release
	wait $pid || fail "server: $(cat "$tmp/err")"
	grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
	[ "$(git rev-parse HEAD)" = "$head" ] || fail "HEAD moved: $(git log --oneline -3)"
	[ "$(staged_names)" = "c " ] || fail "staged: $(staged_names)"
	[ ! -d .git/rebase-merge ] || fail "a rebase in progress"
	[ "$(head -n 1 a)" = A ] || fail "a lost its change"
	git reset -q
}

# a commit outside the series, refused: c staged as the fixup begins
# to stage its lines stays
other=$(git commit-tree "$(git rev-parse HEAD^{tree})" -m other </dev/null)
paused_fixup fixup:staging "$other"
git add c
fixup_refused

# refused, with c staged after the staging and a newer a while the
# staging is taken back path by path: both stay
pause_at "fixup:staged+txn:revert"
fixup_req "$other" | GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
git add c
pause_release
pause_reached $pid
cp a "$tmp/a"
printf 'A\n2\n3\nnewer\n' >a
git add a
newer=$(git rev-parse :a)
cp "$tmp/a" a
pause_release
# the take back tries again from the index the other git left
pause_reached $pid
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(git rev-parse :a)" = "$newer" ] || fail "the newer a was unstaged"
[ "$(staged_names)" = "a c " ] || fail "staged: $(staged_names)"
git reset -q

# refused, with c staged after the staging and b while the staging is
# taken back: both stay, and the lines of a are unstaged on the retry
pause_at "fixup:staged+txn:revert"
fixup_req "$other" | GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
git add c
pause_release
pause_reached $pid
printf '1\nb3\n3\n' >b
git add b
pause_release
pause_reached $pid
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(staged_names)" = "b c " ] || fail "staged after the retry: $(staged_names)"
git reset -q
git checkout -q -- b

# into an older commit: c staged at the hand-off, refused before the rebase
paused_fixup fixup:handoff "$older"
git add c
fixup_refused
grep -qF 'changed by another git meanwhile' "$tmp/out" ||
	fail "why: $(cat "$tmp/out")"

# into HEAD: c staged as the fixup begins to stage, refused
paused_fixup fixup:staging "$head"
git add c
fixup_refused

# into HEAD: c staged while HEAD is amended, the amend goes back
paused_fixup fixup:amend "$head"
git add c
fixup_refused

# into HEAD: another git commits b as the amend begins, refused, and
# HEAD stays at that commit
printf 'b2\n' >b
paused_fixup fixup:amend "$head"
git add b
git commit -q -m "drv: b outside"
outside=$(git rev-parse HEAD)
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$outside" ] || fail "HEAD moved from the outside commit"
[ "$(head -n 1 a)" = A ] || fail "a lost its change"
git reset -q --soft "$head"
git reset -q
git checkout -q -- b

# into the older commit: c staged after the lines were staged, refused
paused_fixup fixup:staged "$older"
git add c
fixup_refused

# and with nobody else, into the older commit
fixup_req "$older" | "$SERVE" >"$tmp/out" 2>"$tmp/err"
grep -qF '"ok":true' "$tmp/out" || fail "fixup-to: $(cat "$tmp/out")"
[ "$(git show HEAD~1:a | head -n 1)" = A ] || fail "not in the older commit"

# absorb: another git stages c as absorb stages its blocks, refused
git reset -q
git checkout -q -- .
printf '1\nTWO!\n3\n' >b
printf '1\n2\n3\nc5\n' >c
head=$(git rev-parse HEAD)
pause_at absorb:stage
echo '{"op":"absorb","range":"HEAD~2..HEAD"}' |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
git add c
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "absorb went through: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "absorb moved HEAD"
[ "$(staged_names)" = "c " ] || fail "staged after absorb: $(staged_names)"
[ "$(sed -n 2p b)" = 'TWO!' ] || fail "b lost its change"
git reset -q
echo '{"op":"absorb","range":"HEAD~2..HEAD"}' | "$SERVE" >"$tmp/out" 2>"$tmp/err"
grep -qF '"ok":true' "$tmp/out" || fail "absorb: $(cat "$tmp/out")"
git log -p -3 | grep -q '^+TWO!$' || fail "TWO! not absorbed"

# a fixup into HEAD, and another git commits b before its undo entry:
# undo refuses, the outside commit stays
git reset -q --hard
head=$(git rev-parse HEAD)
printf 'A2\n2\n3\n' >a
pause_at undo:record
fixup_req "$head" | GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'b9\n' >b
git add b
git commit -q -m "drv: b outside"
outside=$(git rev-parse HEAD)
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":true' "$tmp/out" || fail "fixup into HEAD: $(cat "$tmp/out")"
must_fail carve undo
[ "$(git rev-parse HEAD)" = "$outside" ] || fail "undo rewound the outside commit"
git reset -q --hard "$head"

# below a split, another git stages b as the commit below is amended:
# refused, b stays staged and out of that commit
serve_one '{"op":"split"}'
grep -qF '"ok":true' "$tmp/out" || fail "split: $(cat "$tmp/out")"
below=$(git rev-parse HEAD)
printf 'A3\n2\n3\n' >a
printf 'b10\n' >b
paused_fixup fixup:amend "$below"
git add b
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$below" ] || fail "the commit below was amended"
[ "$(staged_names)" = "b " ] || fail "staged: $(staged_names)"
git reset -q
git checkout -q -- a b

# below the split, another git commits at the amend (empty, the index
# the same): refused, its commit stays and is not amended
printf 'A4\n2\n3\n' >a
paused_fixup fixup:amend "$below"
git commit -q --allow-empty -m "drv: empty outside"
outside=$(git rev-parse HEAD)
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$outside" ] || fail "the outside commit was amended"
git reset -q --soft "$below"
git reset -q
git checkout -q -- a

# below the split, the split's state cannot be written: nothing done
printf 'A5\n2\n3\n' >a
n=$(carve undo --list | wc -l)
mkdir .git/carve/base.tmp
serve_one "$(fixup_req "$below")"
rmdir .git/carve/base.tmp
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$below" ] || fail "HEAD moved: $(git log --oneline -2)"
[ "$(cat .git/carve/base)" = "$below" ] || fail "base: $(cat .git/carve/base)"
[ -z "$(staged_names)" ] || fail "staged: $(staged_names)"
[ "$(carve undo --list | wc -l)" -eq "$n" ] || fail "an undo entry"
git checkout -q -- a
serve_one '{"op":"split-abort"}'
exit 0
