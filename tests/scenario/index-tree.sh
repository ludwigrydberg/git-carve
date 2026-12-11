#!/bin/sh
# SPDX-License-Identifier: MIT
# The tree of the index after a change to it, which the undo entry
# records, is made from the entries that changed instead of by git
# write-tree. With check-index-tree every transaction compares the two
# and fails on a difference, here for index versions 2, 3 and 4, a split index, one without its
# checksum and a sparse index, new and
# emptied folders, a mode change, a symlink, intent-to-add entries, a
# staged rename and a commit of a tree cache made invalid by them. Undo
# then gives back each index before.
. "$(dirname "$0")/../lib.sh"
new_repo
GIT_CARVE_TEST_FLAGS=check-index-tree
export GIT_CARVE_TEST_FLAGS

for v in $INDEX_SETUPS; do
	rm -rf "${tmp:?}/$v"
	git init -q "$tmp/$v" && cd "$tmp/$v" || fail "init"
	mkdir -p top/mid/deep other
	printf 'a1\na2\na3\n' >top/mid/deep/a.c
	printf 'b1\n' >other/b.c
	printf 'c1\n' >c.sh
	ln -s c.sh link
	mkdir outside && echo o >outside/o.c
	commit_all base
	if ! index_setup "$v" top other new; then
		echo "$v: not in $(git version)"
		cd "$tmp" || fail "cd"
		continue
	fi

	# lines, whole files, a new folder, a mode, a link, intent-to-add
	printf 'a1\nA2\na3\n' >top/mid/deep/a.c
	carve stage top/mid/deep/a.c o2,n2 || fail "$v: stage"
	mkdir -p new/sub
	echo n >new/sub/n.c
	carve stage-file new/sub/n.c || fail "$v: a new folder"
	chmod +x c.sh
	carve stage-file c.sh || fail "$v: a mode"
	rm link
	ln -s other/b.c link
	carve stage-file link || fail "$v: a link"
	echo i >ita.c
	git add -N ita.c
	carve unstage top/mid/deep/a.c o2,n2 || fail "$v: unstage beside intent-to-add"
	# a folder emptied, and a rename
	git rm -q other/b.c
	carve unstage-file other/b.c || fail "$v: unstage a removal"
	git rm -q --cached other/b.c
	git mv top/mid/deep/a.c top/a.c
	carve unstage-move top/mid/deep/a.c top/a.c || fail "$v: unstage a rename"
	carve stage-move top/mid/deep/a.c top/a.c || fail "$v: stage a rename"
	carve commit -m "t: all" >/dev/null || fail "$v: commit"

	# undo gives back each index before, the first one last, forced
	# past the changes git rm and git mv made between the steps
	n=0
	while carve undo --force >/dev/null 2>&1; do
		n=$((n + 1))
		[ $n -le 20 ] || fail "$v: undo does not end"
	done
	[ $n -ge 8 ] || fail "$v: only $n steps to undo"
	[ "$(git log -1 --format=%s)" = base ] || fail "$v: commit not undone"
	[ "$(git write-tree)" = "$(git rev-parse HEAD^{tree})" ] ||
		fail "$v: undo did not give back the first index"
done
exit 0
