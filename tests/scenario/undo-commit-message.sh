#!/bin/sh
# SPDX-License-Identifier: MIT
# A commit undone leaves its message as the one being written, to commit
# with again, unless another one is being written meanwhile. Lines that
# start with the comment character (#define) are message too.
. "$(dirname "$0")/../lib.sh"
new_repo

echo a >f.c
commit_all base
draft=$(git rev-parse --git-path CARVE_MESSAGE)

echo b >>f.c
carve stage-file f.c || fail stage
carve commit -m "drv: the subject" >/dev/null || fail commit
[ -s "$draft" ] && fail "a draft after the commit: $(cat "$draft")"
carve undo >/dev/null || fail undo
[ "$(git log -1 --format=%s)" = base ] || fail "not undone"
grep -q '^drv: the subject$' "$draft" || fail "message not kept: $(cat "$draft" 2>&1)"

# another message being written stays
carve commit --draft >/dev/null || fail "commit again"
printf 'drv: the next one\n' >"$draft"
carve undo >/dev/null || fail "undo again"
[ "$(cat "$draft")" = "drv: the next one" ] ||
	fail "the draft replaced: $(cat "$draft")"

# ucm_round <char>: a commit whose subject and a body line start with
# the comment character, undone and committed again from the draft, has
# the same message and tree. A comment written in the draft still goes.
ucm_round() {
	echo "$1" >>f.c
	printf '%s123 adjust timeout\n\nUse this value\n%sdefine TIMEOUT 20\n\nSigned-off-by: T <t@t>\n' \
		"$1" "$1" >"$tmp/hash"
	carve stage-file f.c || fail "stage for $1"
	carve commit -F "$tmp/hash" >/dev/null || fail "commit with $1"
	want=$(git log -1 --format=%B)
	tree=$(git rev-parse HEAD^{tree})
	carve undo >/dev/null || fail "undo the $1 commit"
	cc=$(cat "$draft$CHAR" 2>/dev/null || echo "$1")
	[ "$cc" != "$1" ] || fail "the draft keeps $1 as its comment character"
	printf '%s a note to myself\n' "$cc" >>"$draft"
	carve commit --draft >/dev/null || fail "commit the $1 draft"
	[ "$(git log -1 --format=%B)" = "$want" ] ||
		fail "$1 lines lost: $(git log -1 --format=%B)"
	[ "$(git rev-parse HEAD^{tree})" = "$tree" ] || fail "another tree"
	[ -e "$draft$CHAR" ] && fail "the comment character stays"
	return 0
}
CHAR=_CHAR
carve commit --draft >/dev/null || fail "commit the next one"
ucm_round '#'
git config core.commentChar ';'
ucm_round ';'

# a draft written anew takes the configured character, its comments go
printf 'drv: plain\n; a comment\n#define stays\n' >"$draft"
echo d >>f.c
carve stage-file f.c || fail "stage plain"
carve commit --draft >/dev/null || fail "commit plain"
[ "$(git log -1 --format=%B)" = "$(printf 'drv: plain\n#define stays')" ] ||
	fail "comments of a new draft: $(git log -1 --format=%B)"
exit 0
