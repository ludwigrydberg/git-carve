#!/bin/sh
# SPDX-License-Identifier: MIT
# git-carve-serve's blame: the commits the unstaged lines of a file come
# from, most lines first, as the t and f pickers open on them. The blame
# stops at published history, whose lines come as "published". A file
# without changes and a selection of no lines are refused.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo

printf '1\n2\n3\n' >a.c
commit_all base
git tag v0
printf '1\nTWO\n3\n' >a.c
commit_all "drv: two"
two=$(git rev-parse HEAD)
printf '1\nTWO\nTHREE\n' >a.c
commit_all "drv: three"
three=$(git rev-parse HEAD)
printf 'ONE\ntwo\nthree\n' >a.c

# one removed line: its commit (an added line takes the removed ones of
# its block)
serve_one '{"op":"blame","path":"a.c","sel":"o2"}'
has 1 "\"commits\":[{\"id\":\"$two\",\"lines\":1}],\"total\":1"

# all the lines: most first, and the published one by that name
serve_one '{"op":"blame","path":"a.c"}'
has 1 '"ok":true'
has 1 "{\"id\":\"$two\",\"lines\":1}"
has 1 "{\"id\":\"$three\",\"lines\":1}"
has 1 '{"id":"published","lines":1}'
has 1 '"total":3'

# a line of published history alone
serve_one '{"op":"blame","path":"a.c","sel":"o1"}'
has 1 '"commits":[{"id":"published","lines":1}],"total":1'

# no changes, no such path, a selection of nothing
git checkout -q a.c
serve_one '{"op":"blame","path":"a.c"}'
has 1 '"ok":false'
has 1 'a.c: no changes'
serve_one '{"op":"blame","path":"nope.c"}'
has 1 '"ok":false'
printf 'ONE\n2\n3\n' >a.c
serve_one '{"op":"blame","path":"a.c","sel":"n9"}'
has 1 '"ok":false'
exit 0
