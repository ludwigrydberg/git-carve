#!/bin/sh
# SPDX-License-Identifier: MIT
# tests/linux/run.sh refuses a linked worktree before it starts Docker:
# its .git names a path the container does not have.
. "$(dirname "$0")/../lib.sh"
new_repo

mkdir -p "$tmp/wt/tests/linux"
cp "$TESTS_DIR/linux/run.sh" "$tmp/wt/tests/linux/"
echo "gitdir: /nowhere/.git/worktrees/wt" >"$tmp/wt/.git"
must_fail sh "$tmp/wt/tests/linux/run.sh"
grep -q 'is a linked worktree, run from the main one' "$tmp/must_fail.out" ||
	fail "worktree: $(cat "$tmp/must_fail.out")"
grep -q -i docker "$tmp/must_fail.out" && fail "asked Docker first"
exit 0
