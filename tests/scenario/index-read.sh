#!/bin/sh
# SPDX-License-Identifier: MIT
# git carve reads index entries from the index file itself instead of
# asking git ls-files and git diff-files. With check-index-read every such
# read is compared with what git says and fails on a difference, here for
# index versions 2, 3 and 4, a split index, one without its checksum
# and a sparse index, names that sort around each other (a, a.c,
# a/b), a space and UTF-8, intent-to-add files (one gone, one a folder
# now) and a conflict.
. "$(dirname "$0")/../lib.sh"
new_repo
GIT_CARVE_TEST_FLAGS=check-index-read
export GIT_CARVE_TEST_FLAGS

for v in $INDEX_SETUPS; do
	rm -rf "${tmp:?}/$v"
	git init -q "$tmp/$v" && cd "$tmp/$v" || fail "init"
	mkdir -p a d/e
	printf '1\n2\n' >a.c
	printf 'b\n' >a/b
	printf 's\n' >"sp ace.c"
	printf 'u\n' >"ü.c"
	printf 'g\n' >d/e/g.c
	mkdir outside && echo o >outside/o.c
	commit_all base
	if ! index_setup "$v" a d; then
		echo "$v: not in $(git version)"
		cd "$tmp" || fail "cd"
		continue
	fi

	printf '1\nX\n' >a.c
	carve diff a.c >/dev/null || fail "$v: diff"
	carve stage a.c o2,n2 || fail "$v: stage"
	printf 'S\n' >"sp ace.c"
	carve stage-file "sp ace.c" || fail "$v: a space"
	printf 'U\n' >"ü.c"
	carve discard-file "ü.c" || fail "$v: UTF-8"
	echo i >i.c
	echo gone >gone.c
	echo dir >dir.c
	git add -N i.c gone.c dir.c
	rm gone.c dir.c
	mkdir dir.c
	printf 'I\n' >i.c
	carve discard-file i.c a/b || fail "$v: discard beside intent-to-add"
	git ls-files --error-unmatch i.c >/dev/null 2>&1 &&
		fail "$v: i.c still in the index"
	carve remove d/e/g.c || fail "$v: remove"
	carve undo >/dev/null || fail "$v: undo of the remove"
	rmdir dir.c
	git rm -q --cached gone.c dir.c || fail "$v: rm"

	# a conflict on a.c, one side taken
	git reset -q --hard
	git checkout -q -b side
	printf '1\nside\n' >a.c
	git commit -q -am side
	git checkout -q -
	printf '1\nmain\n' >a.c
	git commit -q -am main
	git merge -q side >/dev/null 2>&1 && fail "$v: no conflict"
	carve resolve --theirs a.c || fail "$v: resolve"
	assert_index_text a.c '1\nside\n'
	cd "$tmp" || fail "cd"
done
exit 0
