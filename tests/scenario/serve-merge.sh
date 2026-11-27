#!/bin/sh
# SPDX-License-Identifier: MIT
# A merge of another git with conflicts lands while git-carve-serve
# stages: the stage has no undo entry, since its index has no tree, and
# undo never takes the merge's staged files away.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo
GIT_EDITOR=false EDITOR=false
export GIT_EDITOR EDITOR

printf '1\n' >a
printf '1\n' >b
printf '1\n' >c
commit_all "drv: base"
git checkout -q -b other
printf 'other\n' >a
printf 'other b\n' >b
commit_all "drv: other"
git checkout -q -
printf 'mine\n' >a
commit_all "drv: mine"
printf '1\nC\n' >c

pause_at undo:begun
echo '{"op":"stage","paths":["c"],"sels":[""]}' |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
git merge -q other >/dev/null 2>&1 && fail "the merge had no conflict"
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":true' "$tmp/out" || fail "stage: $(cat "$tmp/out")"
grep -qF 'not recorded for undo' "$tmp/out" || fail "no warning: $(cat "$tmp/out")"
must_fail carve undo
[ -n "$(git ls-files -u a)" ] || fail "the conflict of a is gone"
[ "$(git show :b)" = "other b" ] || fail "the merged b is not staged"
exit 0
