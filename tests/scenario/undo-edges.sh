#!/bin/sh
# SPDX-License-Identifier: MIT
# Undo where the repository moved on in ways git carve did not do: the
# entry of staged lines after a commit made with git, a fixup-to whose
# conflict git rebase --continue finished, and an index with conflicts.
. "$(dirname "$0")/../lib.sh"
new_repo

printf 'a\nb\nc\n' >f.c
commit_all base
base=$(git rev-parse HEAD)

# --- staged lines, then HEAD moved by git: refused, --force unstages them
printf 'a x\nb\nc y\n' >f.c
carve stage f.c o1,n1
git commit -q --allow-empty -m outside
must_fail carve undo
grep -q 'HEAD has moved' "$tmp/must_fail.out" ||
	fail "moved HEAD: $(cat "$tmp/must_fail.out")"
assert_index_text f.c 'a x\nb\nc\n'
carve undo --force >/dev/null || fail "--force"
assert_index_text f.c 'a\nb\nc\n'
git reset -q --soft "$base"

# --- staged lines whose lines git staged on: the index has changed
carve stage f.c o1,n1
git add f.c
must_fail carve undo
grep -q 'index has changed' "$tmp/must_fail.out" ||
	fail "changed index: $(cat "$tmp/must_fail.out")"
assert_index_text f.c 'a x\nb\nc y\n'
git reset -q
git checkout -q f.c

# --- fixup-to stopped at a conflict, its rebase continued by git: one
# entry once git carve continues
printf 'one\n' >g.c
commit_all C1
printf 'one\nint helper(void)\n{\n\tretrun 1;\n}\nlast\n' >g.c
commit_all C2
printf 'one\nint helper(void)\n{\n\tretrun 1;\n} /* helper */\nlast\n' >g.c
commit_all C3
tip=$(git rev-parse HEAD)
printf 'one\nint helper(void)\n{\n\treturn 1;\n} /* helper */\nlast\n' >g.c
must_fail carve fixup-to HEAD~1 g.c o4,n4
grep -q 'conflicted file' "$tmp/must_fail.out" ||
	fail "no conflict: $(cat "$tmp/must_fail.out")"
printf 'one\nint helper(void)\n{\n\treturn 1;\n} /* helper */\nlast\n' >g.c
git add g.c
GIT_EDITOR=true git rebase --continue >/dev/null 2>&1 ||
	fail "git rebase --continue"
[ "$(git rev-parse HEAD)" != "$tip" ] || fail "the fixup did nothing"
# still in progress, which only continue ends after it checked the series
must_fail carve undo
grep -q 'abort.* undoes it' "$tmp/must_fail.out" ||
	fail "undo in the fixup: $(cat "$tmp/must_fail.out")"
carve continue >/dev/null || fail "continue after git continued"
carve undo >/dev/null || fail "undo of the fixup continued by git"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "HEAD after the undo"
[ "$(short_status)" = " M g.c" ] || fail "fix not back: $(short_status)"
git checkout -q g.c

# --- an index with conflicts: undo says so
git checkout -q -b other
printf 'a z\nb\nc\n' >f.c
git commit -qam other
git checkout -q -
printf 'a x\nb\nc\n' >f.c
carve stage-file f.c
carve commit -m mine >/dev/null
must_fail git merge -q other
must_fail carve undo
grep -q 'index has conflicts' "$tmp/must_fail.out" ||
	fail "conflicts: $(cat "$tmp/must_fail.out")"
exit 0
