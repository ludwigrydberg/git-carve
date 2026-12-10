#!/bin/sh
# SPDX-License-Identifier: MIT
# fixup-to into an older commit goes without a rebase (git replay, git
# 2.44 and newer) and makes the very commits the rebase makes: the same
# ids, as the dates are fixed here, the same index and the same files.
# Neither the index nor the work tree is written, so your other changes
# stay as they are. Where a later commit conflicts, the rebase does it
# as before. absorb into several commits runs the steps of the rebase on
# trees (git merge-tree and git fast-import, git 2.49 and newer) with the
# same result.
. "$(dirname "$0")/../lib.sh"
new_repo

need_git_replay

i=1; while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
printf 'b 1\nb 2\n' >b.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
edit "l 10" "l 10 P1"; commit_all P1
edit "l 20" "l 20 P2"; commit_all P2
edit "l 35" "l 35 P3"; commit_all P3
echo "c 1" >c.c; commit_all P4
src=$(pwd)

# a line next to P2's, staged, or as the lines given
fix='edit "l 21" "l 21 fix" && git add a.c'
fixwt='edit "l 21" "l 21 fix"'
mine='echo "c 1 mine" >c.c && echo new >new.c'
same_as_rebase "staged" "$fix" fixup-to --cached HEAD~2
same_as_rebase "staged, yours elsewhere" "$fix && $mine" \
	fixup-to --cached HEAD~2
same_as_rebase "lines" "$fixwt" fixup-to HEAD~2 a.c n21
same_as_rebase "lines, yours elsewhere" "$fixwt && $mine" \
	fixup-to HEAD~2 a.c n21
same_as_rebase "two files" \
	'edit "l 3" "l 3 fix" && echo b 3 >>b.c && git add a.c b.c' \
	fixup-to --cached HEAD~3

# absorb into two commits at once: the steps of the rebase on trees
absorb='edit "l 10 P1" "l 10 P1 fixed" && edit "l 35 P3" "l 35 P3 fixed"'
same_as_rebase "absorb" "$absorb" absorb --apply
if have_merge_tree_stream; then
	grep -q ' git fast-import ' "$tmp/trace" ||
		fail "absorb: not without a rebase: $(cat "$tmp/trace")"
	grep -q ' git rebase ' "$tmp/trace" && fail "absorb: a rebase ran"
fi
same_as_rebase "absorb, yours elsewhere" "$absorb && $mine" absorb --apply
# the entries of the index and your files stay
cd "$tmp" && rm -rf one && cp -R "$src" one && cd one || fail cd
edit "l 21" "l 21 fix"
git add a.c
echo "c 1 mine" >c.c
index=$(git ls-files -s)
"$CARVE_CLI" fixup-to --cached HEAD~2 >/dev/null || fail "fixup-to"
[ "$(git ls-files -s)" = "$index" ] || fail "the index changed"
[ "$(cat c.c)" = "c 1 mine" ] || fail "c.c: $(cat c.c)"
git show HEAD~2 | grep -q '^+l 21 fix$' || fail "not in P2: $(git show HEAD~2)"
[ -z "$(git diff --cached)" ] || fail "still staged: $(git diff --cached)"
# undo puts HEAD back with the change staged
"$CARVE_CLI" undo >/dev/null || fail "undo"
[ "$(git log -1 --format=%s HEAD~2)" = P2 ] || fail "undo: HEAD"
git show HEAD~2 | grep -q 'l 21 fix' && fail "undo: still in P2"
git diff --cached | grep -q '^+l 21 fix$' || fail "undo: not staged"

# the trace says how
cd "$tmp" && rm -rf one && cp -R "$src" one && cd one || fail cd
edit "l 21" "l 21 fix"
git add a.c
env GIT_CARVE_TRACE="$tmp/trace.last" "$CARVE_CLI" fixup-to --cached HEAD~2 \
	>/dev/null || fail "fixup-to, traced"
grep -q ' git replay ' "$tmp/trace.last" ||
	fail "not without a rebase: $(cat "$tmp/trace.last")"
grep -q ' git rebase \| git reset \| git stash \| git restore ' \
	"$tmp/trace.last" &&
	fail "a rebase ran: $(cat "$tmp/trace.last")"

exit 0
