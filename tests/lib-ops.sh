# shellcheck shell=sh
# SPDX-License-Identifier: MIT
# The series and the operations of the tests that interrupt operations
# (crash.sh, rollback.sh). ops_template makes the template repository
# $tmpl, op <i> sets _o (the name), _p (the preparation), _c (the
# command) and _back for operation i of OPS. _back says that abort goes
# back before the preparation, to where _bp prepares. With TEST_SHARD=k/n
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
	# a typo of C2 next to the line C3 changes: its fix conflicts
	printf 'one\nint helper(void)\n{\n\tretrun 1;\n}\nlast\n' >g.c
	commit_all C2
	edit "l 30" "l 30 C3"
	printf 'one\nint helper(void)\n{\n\tretrun 1;\n} /* h */\nlast\n' >g.c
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

# the fix of C2's typo in the work tree, a fixup-to of it stopped at its
# conflict with C3, and its resolution
FIX='printf "one\nint helper(void)\n{\n\treturn 1;\n} /* h */\nlast\n" >g.c'
STOPPED="$FIX"' && ! carve fixup-to HEAD~1 g.c o4,n4 >/dev/null 2>&1'
RESOLVED="$STOPPED"' && printf "one\nint helper(void)\n{\n\treturn 1;\n} /* h */\nlast\n" >g.c &&
	git add g.c'

# an unrelated staged change, for the operations that take one
STAGED='echo staged >>s.c && git add s.c'

# the operations, as names, preparations and commands
op() {
	_back='' _bp=:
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
		carve commit -m part >/dev/null && carve stage-file a.c g.c &&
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
		carve commit -m part >/dev/null && carve stage-file a.c g.c &&
		carve commit -m rest >/dev/null' _c="carve split --finish" ;;
	# the operation stopped at a conflict, abort goes back before it,
	# the fix in the work tree
	17) _o="continue" _back=1 _bp=$FIX _p="$RESOLVED" _c="carve continue" ;;
	18) _o="abort" _back=1 _bp=$FIX _p="$STOPPED" _c="carve abort" ;;
	19) _o="resolve" _back=1 _bp=$FIX _p="$STOPPED"
	    _c="carve resolve --theirs g.c" ;;
	# the commands of the index and the work tree
	20) _o="discard" _p='edit "l 5" "l 5 x"; edit "l 35" "l 35 x"'
	    _c="carve discard a.c o5,n5" ;;
	21) _o="discard-file" _p='edit "l 5" "l 5 x"; '"$STAGED"
	    _c="carve discard-file a.c" ;;
	22) _o="remove" _p=":" _c="carve remove s.c" ;;
	23) _o="ignore" _p=":" _c="carve ignore u.txt" ;;
	24) _o="set-staged" _p='edit "l 5" "l 5 x"; echo "l 5 y" >mine.txt'
	    _c="carve set-staged a.c n5 mine.txt" ;;
	25) _o="substitute" _p='edit "l 5" "l 5 x"'
	    _c="carve substitute a.c n5 s/x/y/" ;;
	26) _o="stage-file" _p='edit "l 5" "l 5 x"; '"$STAGED"
	    _c="carve stage-file a.c" ;;
	27) _o="unstage" _p='edit "l 5" "l 5 x"; edit "l 35" "l 35 x"; git add a.c'
	    _c="carve unstage a.c o5,n5" ;;
	28) _o="unstage-file" _p='edit "l 5" "l 5 x"; git add a.c; '"$STAGED"
	    _c="carve unstage-file a.c" ;;
	29) _o="stage-move" _p='mv s.c t.c && git add -N t.c'
	    _c="carve stage-move s.c t.c" ;;
	30) _o="unstage-move" _p='git mv s.c t.c' _c="carve unstage-move s.c t.c" ;;
	# the commands of commits and their messages
	31) _o="fixup" _p='edit "l 5" "l 5 x"; git add a.c' _c="carve fixup HEAD~1" ;;
	32) _o="reword" _p=":" _c="carve reword HEAD~1 -m better" ;;
	33) _o="edit" _p='git show HEAD~1:a.c | sed "s/^l 20 C2$/l 20 C2 e/" >mine.txt'
	    _c="carve edit HEAD~1 a.c n20 mine.txt" ;;
	34) _o="signoff" _p=":" _c="carve signoff" ;;
	35) _o="trailer" _p=":" _c="carve trailer -v T<t@t> Acked-by HEAD~1" ;;
	36) _o="trailer-tidy" _p='git commit -q --allow-empty -m "x

Acked-by: T <t@t>
Acked-by: T <t@t>"' _c="carve trailer-tidy HEAD" ;;
	37) _o="message" _p='echo "drv: a draft" >draft.txt'
	    _c="carve message --set draft.txt" ;;
	38) _o="gc" _p=":" _c="carve gc --force" ;;
	# whole commits: C1 out of the series, then on top of it
	39) _o="drop-commit" _p=":" _c="carve drop-commit HEAD~2" ;;
	40) _o="move-commit" _p="$STAGED" _c="carve move-commit HEAD~2 HEAD" ;;
	esac
}
OPS=41

# without <fields> <state>: the state without its index (2) or its work
# tree (3) or both ("2 3"), for an operation that says it left them as
# they were
without() {
	echo "$2" | awk -v f="$1" 'NR == 1 { n = split(f, a, " ")
		for (i = 1; i <= n; i++) $a[i] = "" } { print }'
}

# done_but_said <err>: $_now is $_done but for the index or the work tree
# or both, and the operation said so in <err>
done_but_said() {
	_f=
	grep -q -e 'what you had staged is unstaged now' \
		-e 'your index still has the lines' "$1" && _f=2
	grep -q -e 'the lines stay in your work tree' \
		-e 'your work tree has the lines as they were' "$1" &&
		_f="$_f 3"
	[ -n "$_f" ] && [ "$(without "$_f" "$_now")" = "$(without "$_f" "$_done")" ]
}

# op_mine <i>: operation i is of this part, every n-th from the k-th
op_mine() {
	_om_k=${TEST_SHARD%/*} _om_n=${TEST_SHARD#*/}
	[ -n "${TEST_SHARD:-}" ] || _om_k=1 _om_n=1
	[ $(($1 % _om_n)) = $((_om_k - 1)) ]
}
