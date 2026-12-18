#!/bin/sh
# SPDX-License-Identifier: MIT
# A person trailer on a commit offers its author right after you, though
# no trailer names them yet, before the people of the history's
# trailers. scenario/serve-trailer-authors.sh has the duplicates.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

echo a >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
echo b >>a.c
git add a.c
GIT_AUTHOR_NAME=Ann GIT_AUTHOR_EMAIL=ann@x git commit -q -m "drv: b" \
	-m "Reviewed-by: Cy <cy@x>"
echo c >>a.c
GIT_AUTHOR_NAME=Bob GIT_AUTHOR_EMAIL=bob@x git commit -q -a -m "drv: c"

# author_rows: the rows of the person list, without the pane and box sides
# around them (x x without UTF-8) or the cursor
author_rows() {
	screen | sed -n '/who?/,/Someone else/p' |
		sed -e 's/^x *x[ >]//' -e 's/ *x *x *$//'
}

tui_start
wait_screen "work tree"
keys 1 g g j T
wait_screen "Add a trailer to $(git rev-parse --short=7 HEAD)"
keys j Enter
wait_screen "Reviewed-by: who?"
want="Reviewed-by: who?
T <t@t>  (you)
Bob <bob@x>
Cy <cy@x>
Someone else: type Name <email>"
[ "$(author_rows)" = "$want" ] || fail "rows: $(author_rows)"
keys j Enter
answer_rewrite
wait_screen "added to 1 commit: Reviewed-by: Bob <bob@x>"
[ "$(git log -1 --format=%B)" = "drv: c

Reviewed-by: Bob <bob@x>" ] || fail "message: $(git log -1 --format=%B)"
tui_quit
exit 0
