#!/bin/sh
# SPDX-License-Identifier: MIT
# git-carve-serve says when a request left an undo entry ("undoable"),
# for the client to name the key that takes it back: after staging and
# after a move, not after a no-op, a refusal or a read.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo

printf '1\n2\n3\n' >a
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
printf '1\nTWO\n3\n' >a
commit_all "drv: two"
two=$(git rev-parse HEAD)
printf '1\nTWO\nTHREE\n' >a

# undoable <yes|no> <what>
undoable() {
	grep -q '"ok":true' "$tmp/out" || fail "$2: $(cat "$tmp/out")"
	if [ "$1" = yes ]; then
		grep -q '"undoable":true' "$tmp/out" || fail "$2: no undoable"
	else
		grep -q 'undoable' "$tmp/out" && fail "$2: undoable"
	fi
	true
}

serve_one '{"op":"files"}'
undoable no "files"
serve_one '{"op":"stage","paths":["a"],"sels":["o3,n3"]}'
undoable yes "stage"
serve_one '{"op":"unstage","paths":["a"],"sels":["o3,n3"]}'
undoable yes "unstage"
serve_one "{\"op\":\"fixup-to\",\"commit\":\"$two\",\"paths\":[\"a\"],\"sels\":[\"o3,n3\"],\"yes\":true}"
undoable yes "fixup-to"
# the move took the lines: nothing to stage, no entry
serve_one '{"op":"stage-file","paths":["a"]}'
grep -q '"undoable"' "$tmp/out" && fail "no-op: $(cat "$tmp/out")"
# a refusal: no entry
serve_one '{"op":"fixup-to","commit":"0000000000000000000000000000000000000000","paths":["a"],"sels":["n3"]}'
grep -q '"ok":false' "$tmp/out" || fail "refusal: $(cat "$tmp/out")"
grep -q '"undoable"' "$tmp/out" && fail "refusal: undoable"
exit 0
