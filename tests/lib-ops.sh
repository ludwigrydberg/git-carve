# shellcheck shell=sh
# SPDX-License-Identifier: MIT
# The series and the operations of the tests that interrupt operations
# (crash.sh, rollback.sh). ops_template makes the template repository
# $tmpl, op <i> sets _o (the name), _p (the preparation), _c (the
# command) and _back for operation i of OPS. With TEST_SHARD=k/n
# (tests/run.sh) op_mine <i> says whether i is of this part.
. "$(dirname "$0")/../lib.sh"

ops_template() {
	new_repo tmpl

	i=1
	while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
	echo s >s.c
	echo '*.o' >.gitignore
	ln -s s.c link.c
	commit_all base
	git branch -q up
	git branch -q --set-upstream-to=up
	edit "l 10" "l 10 C1"
	commit_all C1
	edit "l 20" "l 20 C2"
	edit "l 25" "l 25 C2"
	commit_all C2
	edit "l 30" "l 30 C3"
	commit_all C3
	# what git does not track, which no operation may touch
	echo untracked >u.txt
	echo object >build.o
	mkdir -p newdir/sub
	echo x >newdir/x.txt
	echo y >newdir/sub/y.o
	ln -s a.c ulink.c
	ln -s missing dangling
	tmpl=$(pwd)
}

# an unrelated staged change, for the operations that take one
STAGED='echo staged >>s.c && git add s.c'

# the operations, as names, preparations and commands
op() {
	_back=
	case $1 in
	0) _o="split HEAD" _p=":" _c="carve split" ;;
	1) _o="split an older commit" _p=":" _c="carve split HEAD~1" ;;
	2) _o="fixup-to" _p='edit "l 5" "l 5 fix"'
	   _c="carve fixup-to HEAD~2 a.c n5" ;;
	3) _o="defer" _p=":" _c="carve defer HEAD~1 a.c o20,n20 -m deferred" ;;
	4) _o="move" _p="$STAGED" _c="carve move HEAD~1 a.c o25,n25 --into HEAD~2" ;;
	5) _o="absorb" _p='edit "l 20 C2" "l 20 C2 fix"'
	   _c="carve absorb --apply" ;;
	6) _o="split abort" _p='carve split >/dev/null && carve stage a.c n30 &&
		carve commit -m part >/dev/null' _c="carve split --abort" ;;
	7) _o="split finish" _p='carve split >/dev/null && carve stage a.c n30 &&
		carve commit -m part >/dev/null && carve stage-file a.c &&
		carve commit -m rest >/dev/null' _c="carve split --finish" ;;
	8) _o="stage" _p='edit "l 5" "l 5 x"; edit "l 35" "l 35 x"; '"$STAGED"
	   _c="carve stage a.c n5" ;;
	9) _o="commit" _p='edit "l 5" "l 5 x"; carve stage-file a.c'
	   _c="carve commit -m new" ;;
	10) _o="undo" _p='edit "l 5" "l 5 x"; carve stage-file a.c &&
		carve commit -m new >/dev/null' _c="carve undo" ;;
	11) _o="squash" _p='edit "l 5" "l 5 x"; carve stage-file a.c &&
		git commit -q --fixup HEAD~2; '"$STAGED" _c="carve squash" ;;
	12) _o="squash into" _p='edit "l 5" "l 5 x"; git commit -q -am extra; '"$STAGED"
	    _c="carve squash-into HEAD~3 HEAD" ;;
	13) _o="drop" _p="$STAGED" _c="carve drop HEAD~1 a.c o25,n25" ;;
	14) _o="move out" _p="$STAGED" _c="carve move HEAD~1 a.c o25,n25 --out" ;;
	15) _o="fixup-to with intent-to-add" _p='edit "l 5" "l 5 fix";
		echo new >new.c && git add -N new.c'
	    _c="carve fixup-to HEAD~2 a.c n5" ;;
	# killed in the replay, abort goes back to the series before the split
	16) _o="split finish of an older commit" _back=1
	    _p='carve split HEAD~1 >/dev/null && carve stage a.c n20 &&
		carve commit -m part >/dev/null && carve stage-file a.c &&
		carve commit -m rest >/dev/null' _c="carve split --finish" ;;
	esac
}
OPS=17

# op_mine <i>: operation i is of this part, every n-th from the k-th
op_mine() {
	_om_k=${TEST_SHARD%/*} _om_n=${TEST_SHARD#*/}
	[ -n "${TEST_SHARD:-}" ] || _om_k=1 _om_n=1
	[ $(($1 % _om_n)) = $((_om_k - 1)) ]
}
