#!/bin/sh
# SPDX-License-Identifier: MIT
# move of some lines of a file a commit adds, into an older commit or a
# new commit before it, and a carve of them out of HEAD. The older commit
# gets the file with those lines, the commit they came from adds the rest
# and keeps its tree, and the tip tree stays. A pick of that commit would
# add the file a second time, a conflict.
. "$(dirname "$0")/../lib.sh"
new_repo

from_start() {
	git reset -q --hard "$start"
}

echo a >a.c
commit_all base
echo b >>a.c
commit_all one
echo x >x.c
git add x.c
commit_all mid
printf '1\n2\n3\n' >b.c
git add b.c
echo c >>a.c
commit_all two
echo d >>a.c
commit_all three
start=$(git rev-parse HEAD)
tip=$(git rev-parse HEAD^{tree})
two=$(git rev-parse HEAD~1^{tree})

# check_moved <what> <commit with the lines>: the file is there with lines 1
# and 2, two adds line 3 and keeps its tree, and the tip tree stays
check_moved() {
	[ "$(git rev-parse HEAD^{tree})" = "$tip" ] || fail "$1: tip tree"
	[ "$(git rev-parse HEAD~1^{tree})" = "$two" ] || fail "$1: tree of two"
	[ "$(git log -1 --format=%s HEAD~1)" = two ] || fail "$1: two moved"
	[ "$(git show "$2:b.c")" = "$(printf '1\n2')" ] ||
		fail "$1: b.c in $2: $(git show "$2:b.c")"
	[ "$(git log -1 --format=%s "$2")" = "$3" ] ||
		fail "$1: the lines are in $(git log -1 --format=%s "$2")"
	git show HEAD~1 -- b.c | grep -q '^+3$' || fail "$1: two adds 3"
	git show HEAD~1 -- b.c | grep -q '^+1$' && fail "$1: two adds 1"
	[ ! -d .git/rebase-merge ] || fail "$1: a rebase is left"
	[ -z "$(git status --porcelain --untracked-files=no)" ] ||
		fail "$1: dirty: $(git status --short)"
}

# into the commit right before, and into one with a commit between
carve move HEAD~1 b.c n1-2 --into HEAD~2 >"$tmp/out" 2>&1 ||
	fail "into mid: $(cat "$tmp/out")"
check_moved "into mid" HEAD~2 mid
from_start
carve move HEAD~1 b.c n1-2 --into HEAD~3 >"$tmp/out" 2>&1 ||
	fail "into one: $(cat "$tmp/out")"
check_moved "into one" HEAD~3 one
git show HEAD~2:b.c >/dev/null 2>&1 || fail "mid has no b.c"

# into a new commit before the commit, and further down
from_start
carve move HEAD~1 b.c n1-2 --new-before HEAD~1 -m first >"$tmp/out" 2>&1 ||
	fail "new before: $(cat "$tmp/out")"
check_moved "new before" HEAD~2 first
from_start
carve move HEAD~1 b.c n1-2 --new-after HEAD~3 -m first >"$tmp/out" 2>&1 ||
	fail "new after one: $(cat "$tmp/out")"
check_moved "new after one" HEAD~3 first

# out of HEAD into a new commit before it
from_start
git reset -q --hard HEAD~1
tip=$(git rev-parse HEAD^{tree})
carve move HEAD b.c n1-2 --new-before HEAD -m first >"$tmp/out" 2>&1 ||
	fail "carve: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD^{tree})" = "$tip" ] || fail "carve: tip tree"
[ "$(git show HEAD~1:b.c)" = "$(printf '1\n2')" ] || fail "carve: b.c"
git show HEAD -- b.c | grep -q '^+3$' || fail "carve: HEAD adds 3"
exit 0
