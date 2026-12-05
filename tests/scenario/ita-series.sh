#!/bin/sh
# SPDX-License-Identifier: MIT
# A file marked intent-to-add (git add -N, Space on a new file) does not
# stop an operation on older commits that keeps your changes, which git
# stash create would refuse. defer and split take no changes at all.
# Afterwards it is there with its content and marked as before, and your
# other changes are kept too.
. "$(dirname "$0")/../lib.sh"
new_repo

i=1
while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
echo b >b.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
edit "l 10" "l 10 C1"
commit_all C1
edit "l 20" "l 20 C2"
edit "l 25" "l 25 C2"
commit_all C2
edit "l 30" "l 30 C3"
commit_all C3
src=$(pwd)

# with_ita <name> <prepare> <carve args...>: in a copy with new.c marked
# intent-to-add and b.c edited, which must stay so
with_ita() {
	_n=$1 _p=$2
	shift 2
	cd "$tmp" && rm -rf w && cp -R "$src" w && cd w || fail cd
	eval "$_p" || fail "$_n: prepare"
	printf 'new 1\nnew 2\n' >new.c
	git add -N new.c
	echo "b mine" >>b.c
	_head=$(git rev-parse HEAD)
	env GIT_CARVE_TEST_FLAGS=no-fast-move "$CARVE_CLI" "$@" \
		>"$tmp/out" 2>&1 || fail "$_n: $(cat "$tmp/out")"
	[ "$(git rev-parse HEAD)" != "$_head" ] || fail "$_n: nothing done"
	[ "$(printf 'new 1\nnew 2\n')" = "$(cat new.c)" ] ||
		fail "$_n: new.c is $(cat new.c 2>&1)"
	[ "$(git status --porcelain new.c)" = " A new.c" ] ||
		fail "$_n: new.c is not intent-to-add: $(git status --porcelain)"
	[ "$(tail -1 b.c)" = "b mine" ] || fail "$_n: the edit of b.c is lost"
	[ "$(git diff --cached --name-only)" = "" ] ||
		fail "$_n: staged $(git diff --cached --name-only)"
	git rev-parse -q --verify refs/worktree/carve/worktree >/dev/null &&
		fail "$_n: the snapshot is left"
	echo "$_n: ok"
}

with_ita fixup-to 'edit "l 5" "l 5 fix"' fixup-to HEAD~2 a.c n5
with_ita move : move HEAD~1 a.c o25,n25 --into HEAD~2
with_ita drop : drop HEAD~1 a.c o25,n25
with_ita squash 'edit "l 35" "l 35 x" && git commit -q --fixup HEAD~2 a.c' squash
with_ita absorb 'edit "l 20 C2" "l 20 C2 fix"' absorb --apply
exit 0
