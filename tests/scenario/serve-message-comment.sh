#!/bin/sh
# SPDX-License-Identifier: MIT
# The template of a split's first commit through git-carve-serve, from a
# message with a line that starts with # (#define), names another comment
# character. set-message keeps it with the draft, and the commit has
# the whole message while a comment written in the draft goes.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo

echo a >a.c
echo b >b.c
commit_all base
echo a2 >>a.c
echo b2 >>b.c
printf 'drv: two things\n\nUse this value\n#define TIMEOUT 20\n' >"$tmp/msg"
carve stage-file a.c && carve stage-file b.c || fail stage
carve commit -F "$tmp/msg" >/dev/null || fail commit
carve split >/dev/null || fail split
carve stage-file a.c || fail "stage a part"

serve_one '{"op":"template"}'
has 1 '"comment":";"'
has 1 '#define TIMEOUT 20'
serve_one '{"op":"set-message","comment":";","text":"drv: two things\n\nUse this value\n#define TIMEOUT 20\n; a note to myself\n"}'
has 1 '"ok":true'
serve_one '{"op":"commit","draft":true}'
has 1 '"ok":true'
[ "$(git log -1 --format=%B)" = "$(printf 'drv: two things\n\nUse this value\n#define TIMEOUT 20')" ] ||
	fail "the first part: $(git log -1 --format=%B)"
[ -e "$(git rev-parse --git-path CARVE_MESSAGE)_CHAR" ] &&
	fail "the comment character stays after the commit"

# the later parts quote the message below the scissors with it too
carve stage-file b.c || fail "stage the rest"
serve_one '{"op":"template"}'
has 1 '"comment":";"'
has 1 '; #define TIMEOUT 20'
carve commit -m "drv: the rest" >/dev/null || fail "commit the rest"
carve split --finish >/dev/null || fail finish

# outside a split the configured character
echo a3 >>a.c
carve stage-file a.c || fail "stage again"
serve_one '{"op":"template"}'
has 1 '"comment":"#"'
exit 0
