#!/bin/sh
# SPDX-License-Identifier: MIT
# A drop of lines that stops on a conflict: abort leaves no undo entry,
# and a drop continued is one entry whose undo puts the files back too.
. "$(dirname "$0")/../lib.sh"
new_repo


echo root >root.c
commit_all root
printf 'a\n' >f.c
commit_all one
printf 'a\nb\nc\n' >f.c
commit_all two
printf 'A\nb\nc\n' >f.c
commit_all three
top=$(git rev-parse HEAD)
before="$top $(git write-tree) $(worktree_state)"
n0=$(undo_count)

must_fail carve drop HEAD~1 f.c n2
grep -q 'conflict' "$tmp/must_fail.out" || fail "no stop: $(cat "$tmp/must_fail.out")"
carve abort >/dev/null || fail abort
[ "$(git rev-parse HEAD) $(git write-tree) $(worktree_state)" = "$before" ] ||
	fail "abort: not as before"
[ "$(undo_count)" = "$n0" ] || fail "abort recorded: $(carve undo --list)"

must_fail carve drop HEAD~1 f.c n2
printf 'A\nc\n' >f.c
git add f.c
carve continue >/dev/null || fail continue
[ "$(undo_count)" = $((n0 + 1)) ] || fail "one entry: $(carve undo --list)"
carve undo >/dev/null || fail undo
[ "$(git rev-parse HEAD) $(git write-tree) $(worktree_state)" = "$before" ] ||
	fail "undo: not as before: $(git status --short)"
exit 0
