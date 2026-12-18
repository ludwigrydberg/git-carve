#!/bin/sh
# SPDX-License-Identifier: MIT
# What git-carve-serve offers t to move into: the commits of series, the
# published base left out, and none at all when every commit is
# published. A move into a published commit is refused all the same.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo

printf 'a\n' >a.c
commit_all "drv: base"
git tag v0
base=$(git rev-parse HEAD)
printf 'a\nb\n' >a.c
commit_all "drv: one"
printf 'a\nb\nc\n' >a.c
commit_all "drv: two"
printf 'A\nb\nc\n' >a.c
head=$(git rev-parse HEAD)

serve_one '{"op":"series"}'
has 1 '"subject":"drv: two"'
has 1 '"subject":"drv: one"'
grep -q '"subject":"drv: base"' "$tmp/out" && fail "the base offered: $(answer 1)"

serve_one "{\"op\":\"fixup-to\",\"commit\":\"$base\",\"paths\":[\"a.c\"],\"sels\":[\"\"]}"
has 1 '"ok":false'
has 1 'is published'
[ "$(git rev-parse HEAD)" = "$head" ] || fail "HEAD moved"
[ "$(git rev-parse v0)" = "$base" ] || fail "v0 moved"

git tag v1
serve_one '{"op":"series"}'
has 1 '"commits":[]'
exit 0
