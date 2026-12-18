#!/bin/sh
# SPDX-License-Identifier: MIT
# git-carve-serve's trailer-menu offers the authors of the commits a
# trailer goes on after you, even without a trailer of theirs, each
# person once by email: an author who is you or already in the trailers
# of the history is not listed twice. The message being written has no
# commits and no authors.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo

echo a >a.c
git add a.c
GIT_AUTHOR_NAME=Ann GIT_AUTHOR_EMAIL=ann@x git commit -q -m a \
	-m "Reviewed-by: Cy <cy@x>"
cy=$(git rev-parse HEAD)
echo b >>a.c
GIT_AUTHOR_NAME=Bob GIT_AUTHOR_EMAIL=bob@x git commit -q -a -m b
bob=$(git rev-parse HEAD)
echo c >>a.c
GIT_AUTHOR_NAME="T too" GIT_AUTHOR_EMAIL=T@T git commit -q -a -m c
me=$(git rev-parse HEAD)
echo d >>a.c
GIT_AUTHOR_NAME=Cyril GIT_AUTHOR_EMAIL=CY@x git commit -q -a -m d
cyril=$(git rev-parse HEAD)

# people <commits json> <people json>: the people trailer-menu gives
people() {
	serve_one "{\"op\":\"trailer-menu\",\"commits\":$1}"
	has 1 "\"people\":[$2],\"you\":true"
}

# the draft: you and the history
people '[]' '"T <t@t>","Cy <cy@x>"'
# Bob without a trailer, after you
people "[\"$bob\"]" '"T <t@t>","Bob <bob@x>","Cy <cy@x>"'
# the author is you: once, as you
people "[\"$me\"]" '"T <t@t>","Cy <cy@x>"'
# the author is in the trailers: once, as the author
people "[\"$cyril\"]" '"T <t@t>","Cyril <CY@x>"'
# two commits, in their order
people "[\"$bob\",\"$cy\"]" '"T <t@t>","Bob <bob@x>","Ann <ann@x>","Cy <cy@x>"'
exit 0
