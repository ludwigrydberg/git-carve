#!/bin/sh
# SPDX-License-Identifier: MIT
# git-carve-serve's trailer-menu in a repository without commits: an
# empty history, with you as the only person where your name and email
# are set and nobody where they are not.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo
echo a >a.c

serve_one '{"op":"trailer-menu"}'
has 1 '"ok":true'
has 1 '"people":["T <t@t>"],"you":true'

GIT_COMMITTER_NAME='' GIT_COMMITTER_EMAIL='' EMAIL=''
export GIT_COMMITTER_NAME GIT_COMMITTER_EMAIL EMAIL
serve_one '{"op":"trailer-menu"}'
has 1 '"ok":true'
has 1 '"people":[],"you":false'
exit 0
