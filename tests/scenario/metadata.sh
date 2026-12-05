#!/bin/sh
# SPDX-License-Identifier: MIT
# What the operations on a series keep of each commit besides its tree.
# Every commit has its own author, author date and a message with a body
# and trailers. After split, fixup-to, defer, move, drop, absorb, squash
# and squash into every commit of the series that is still there has its
# author, author date and message as before, and they are in the same
# order. The commits an operation makes or squashes into another are left
# out, by their subjects.
. "$(dirname "$0")/../lib.sh"
new_repo tmpl

i=1
while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
# commit_as <n> <line> [<line>]: commit n, its own author and date, a body
# and trailers
commit_as() {
	edit "l $2" "l $2 C$1"
	[ -n "$3" ] && edit "l $3" "l $3 C$1"
	git add -A
	env GIT_AUTHOR_NAME="Author $1" GIT_AUTHOR_EMAIL="a$1@example.org" \
		GIT_AUTHOR_DATE="2021-0$1-0$1T0$1:00:00+0$1:00" \
		git -c commit.gpgsign=false commit -q -F - <<EOF || fail "commit C$1"
drv: change $1

The body of C$1,
over two lines.

Reviewed-by: R$1 <r$1@example.org>
Signed-off-by: Author $1 <a$1@example.org>
EOF
}
commit_as 1 10
commit_as 2 20 25
commit_as 3 30
commit_as 4 35
tmpl=$(pwd)

# meta: author, date and message of each commit of the series but the
# new ones (their subjects in $new), oldest first, as one hash a line
meta() {
	git rev-list --reverse up..HEAD | while read -r c; do
		s=$(git log -1 --format=%s "$c")
		case " $new " in *" $s "*) continue ;; esac
		git log -1 --format='%an%n%ae%n%ad%n%B' --date=raw "$c" |
			git hash-object --stdin
	done
}
_w=$(mktemp -d "$tmp/w.XXXXXX") || fail "mktemp"
fresh :
before=$(meta)

# keeps <name> <prepare> <command> [<expected meta>]: the commands from a
# fresh copy, then the metadata as before (or as given)
keeps() {
	fresh "$2"
	new=${new:-}
	eval "$3" >"$_w/out" 2>&1 || fail "$1: $(cat "$_w/out")"
	carve status | grep -q "nothing in progress" ||
		fail "$1: left in progress: $(carve status)"
	[ "$(meta)" = "${4:-$before}" ] || {
		git log --format='%h %an %ad %s' --date=raw up..HEAD >&2
		fail "$1: the metadata changed"
	}
	new=
}

new="part" keeps "split an older commit" : \
	'carve split HEAD~2 && carve stage a.c n25 &&
	carve commit -m part && carve stage-file a.c &&
	git commit -q -C refs/worktree/carve/orig && carve split --finish'
keeps "fixup-to" 'edit "l 5" "l 5 fix"' 'carve fixup-to HEAD~2 a.c n5'
new="deferred" keeps "defer" : 'carve defer HEAD~2 a.c o25,n25 -m deferred'
keeps "move into" : 'carve move HEAD~2 a.c o25,n25 --into HEAD~3'
new="moved" keeps "move as a new commit" : \
	'carve move HEAD~2 a.c o20,n20 --new-after HEAD~1 -m moved'
keeps "drop" : 'carve drop HEAD~2 a.c o25,n25'
keeps "absorb" 'edit "l 20 C2" "l 20 C2 fix"' 'carve absorb --apply'
keeps "squash" 'edit "l 5" "l 5 x"; git add a.c &&
	git commit -q --fixup HEAD~2' 'carve squash'
new="extra" keeps "squash into" 'edit "l 5" "l 5 x"; git commit -q -am extra' \
	'carve squash-into HEAD~3 HEAD'
exit 0
