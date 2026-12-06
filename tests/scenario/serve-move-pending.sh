#!/bin/sh
# SPDX-License-Identifier: MIT
# A move (a reword through the rebase) with an edit to save, while files
# of an earlier operation are still saved to put back, is refused before
# it changes anything: the edit, HEAD, the index, the saved files and
# undo stay. A reword without a rebase saves nothing and goes ahead, the
# edit and the saved files left as they are.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo
GIT_EDITOR=false EDITOR=false
export GIT_EDITOR EDITOR

printf '1\n' >c
printf '1\n' >d
commit_all "drv: base"
printf '2\n' >d
commit_all "drv: two"
printf '3\n' >d
commit_all "drv: three"
# files an earlier operation left saved
git update-ref refs/worktree/carve/worktree "$(git rev-parse HEAD)"
pending=$(git rev-parse refs/worktree/carve/worktree)
printf 'fresh edit\n' >c
head=$(git rev-parse HEAD)
index=$(git ls-files -s | git hash-object --stdin)
n=$(carve undo --list | wc -l)

req=$(printf '{"op":"reword","commit":"%s","message":"drv: reworded"}' "$(git rev-parse HEAD~1)")
(GIT_CARVE_TEST_FLAGS=no-fast-move && export GIT_CARVE_TEST_FLAGS &&
	serve_one "$req")
grep -qF 'still saved in refs/worktree/carve/worktree' "$tmp/out" ||
	fail "reword: $(cat "$tmp/out")"
[ "$(cat c)" = "fresh edit" ] || fail "the reword took the fresh edit: $(cat c)"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "HEAD moved"
[ "$(git ls-files -s | git hash-object --stdin)" = "$index" ] || fail "the index changed"
[ "$(git rev-parse refs/worktree/carve/worktree)" = "$pending" ] ||
	fail "the saved files were replaced"
[ "$(carve undo --list | wc -l)" -eq "$n" ] || fail "the refused reword has an undo entry"

# without a rebase
have_git_replay || exit 0
serve_one "$req"
grep -qF 'has its new message' "$tmp/out" || fail "fast reword: $(cat "$tmp/out")"
[ "$(git log -1 --format=%s HEAD~1)" = "drv: reworded" ] || fail "no new message"
[ "$(cat c)" = "fresh edit" ] || fail "the fast reword took the fresh edit"
[ "$(git ls-files -s | git hash-object --stdin)" = "$index" ] ||
	fail "the fast reword changed the index"
[ "$(git rev-parse refs/worktree/carve/worktree)" = "$pending" ] ||
	fail "the fast reword replaced the saved files"
exit 0
