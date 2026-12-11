#!/bin/sh
# SPDX-License-Identifier: MIT
# place says where a line of a commit is in the work tree, as E opens it:
# moved by the lines added above it since, the nearest line when it
# changed since, the new name of a renamed file, and a refusal for a file
# deleted since. Without a line it is the first line the commit changes,
# and -w gives the first line the work tree changes.
. "$(dirname "$0")/../lib.sh"
new_repo

seq 1 20 >a
commit_all one
sed 's/^5$/five/' a >x && mv x a
commit_all two
c=$(git rev-parse HEAD)
{ printf 'x\ny\n'; cat a; } >x && mv x a
commit_all three

assert_eq "$(carve place "$c" a)" "a:7"
assert_eq "$(carve place "$c" a 10)" "a:12"
# the line changed since: the nearest, said on a second line
sed 's/^five$/FIVE/' a >x && mv x a
commit_all four
assert_eq "$(carve place "$c" a 5)" "a:7
the line changed since the commit: opened at the nearest"
# a rename is followed, a deletion refused
git mv a b
commit_all moved
assert_eq "$(carve place "$c" a 10)" "b:12"
git rm -q b
commit_all gone
out=$(carve place "$c" a 10 2>&1) && fail "a deleted file: $out"
assert_eq "$out" "git-carve-cli: a is not in the work tree (deleted since $(git rev-parse --short=7 "$c"))"

# the work tree's first change, staged or not
seq 1 9 >w
commit_all w
sed 's/^4$/four/' w >x && mv x w
assert_eq "$(carve place -w w)" "w:4"
git add w
assert_eq "$(carve place -w w)" "w:4"
out=$(carve place -w nope 2>&1) && fail "no file: $out"
exit 0
