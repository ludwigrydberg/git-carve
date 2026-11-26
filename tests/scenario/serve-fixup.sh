#!/bin/sh
# SPDX-License-Identifier: MIT
# fixup-to of lines owns exactly what it staged. Another git that stages
# as it begins keeps its stage when the fixup is refused. One that
# stages at the hand-off to the rebase makes it refuse with nothing done
# but that stage. One that stages while HEAD is amended makes the amend
# go back.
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

# into an older commit: c staged at the hand-off, refused before the rebase
paused_fixup fixup:handoff "$older"
git add c
fixup_refused
grep -qF 'changed by another git meanwhile' "$tmp/out" ||
	fail "why: $(cat "$tmp/out")"

# into HEAD: c staged while HEAD is amended, the amend goes back
paused_fixup fixup:amend "$head"
git add c
fixup_refused

# and with nobody else, into the older commit
fixup_req "$older" | "$SERVE" >"$tmp/out" 2>"$tmp/err"
grep -qF '"ok":true' "$tmp/out" || fail "fixup-to: $(cat "$tmp/out")"
[ "$(git show HEAD~1:a | head -n 1)" = A ] || fail "not in the older commit"
exit 0
