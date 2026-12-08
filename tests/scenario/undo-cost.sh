#!/bin/sh
# SPDX-License-Identifier: MIT
# The cost of undo on a large index, as on a kernel tree of 96k files.
# Recording a line stage must not run git write-tree at all, which costs
# 0.17 s each there. The tree before comes from the last entry, the tree
# after from the entries the stage changed.
# Undo must keep the stat data of the entries it does not change. A git
# read-tree would drop it all, and the next git status would hash the
# whole tree again, 4.8 s instead of 0.4 s.
# A commit or a removal after a line stage takes the tree of the index
# from its tree cache, with the folders the stage changed made again, and
# runs no write-tree either.
. "$(dirname "$0")/../lib.sh"
new_repo

printf 'a\nb\nc\n' >f.c
printf 'other\n' >other.c
commit_all base
printf 'A\nb\nC\n' >f.c

# every write-tree, also one with options before it (git -c ... write-tree)
git_shim 'case " $* " in *" write-tree "*) echo write-tree >>"'"$tmp"'/calls";; esac'
export PATH="$tmp/bin:$PATH"

carve stage f.c o1,n1 >/dev/null || fail "stage 1"
: >"$tmp/calls"
carve stage f.c o3,n3 >/dev/null || fail "stage 2"
[ "$(grep -c write-tree "$tmp/calls")" = 0 ] ||
	fail "write-tree $(grep -c write-tree "$tmp/calls") times, want none"
# git touched the index in between, back to write-tree, and still right
git update-index --refresh >/dev/null
touch f.c
git update-index -q --refresh
carve unstage f.c o3,n3 >/dev/null || fail unstage
carve undo >/dev/null && git show :f.c | grep -q '^C$' || fail "undo"

# undo keeps the stat data of other.c
before=$(git ls-files --debug other.c)
carve undo >/dev/null || fail "undo 2"
[ "$(git ls-files --debug other.c)" = "$before" ] ||
	fail "stat data of other.c dropped:
$before
$(git ls-files --debug other.c)"
assert_index_text f.c 'A\nb\nc\n'

# a commit and a removal after a line stage deep in a folder
carve stage f.c o3,n3 >/dev/null || fail "stage 3"
carve commit -m "f: c" >/dev/null || fail "commit f.c"
mkdir -p d/e
printf 'x\ny\n' >d/e/g.c
echo h >d/h.c
commit_all two
printf 'X\ny\n' >d/e/g.c
carve stage d/e/g.c o1,n1 >/dev/null || fail "stage g.c"
: >"$tmp/calls"
carve commit -m "d: g" >/dev/null || fail "commit g.c"
carve remove d/h.c >/dev/null || fail "remove h.c"
[ "$(grep -c write-tree "$tmp/calls")" = 0 ] ||
	fail "commit and remove ran write-tree $(grep -c write-tree "$tmp/calls") times"
carve undo >/dev/null || fail "undo remove"
assert_index_text d/h.c 'h\n'
carve undo >/dev/null || fail "undo commit"
[ "$(git log -1 --format=%s)" = two ] || fail "the commit is still there"
assert_index_text d/e/g.c 'X\ny\n'
exit 0
