#!/bin/sh
# SPDX-License-Identifier: MIT
# A drop, a move out, a move into an older or a newer commit or a new one,
# a defer and an edit of a commit's lines go without a rebase (git replay,
# git 2.44 and newer) and make the very commits the rebase makes: the same
# ids, as the dates are fixed here, the same index and the same files.
# Changes of yours elsewhere stay, staged, unstaged or intent-to-add. Where
# the files it changes have changes of yours, or a later commit conflicts,
# the rebase does it as before.
. "$(dirname "$0")/../lib.sh"
new_repo

need_git_replay
# the index tree for undo checked against write-tree, a warning otherwise
GIT_CARVE_TEST_FLAGS=check-index-tree
export GIT_CARVE_TEST_FLAGS

i=1; while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
printf 'b 1\nb 2\n' >b.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
edit "l 10" "l 10 P1"; commit_all P1
edit "l 20" "l 20 P2"; edit "l 30" "l 30 P2x"; commit_all P2
edit "l 35" "l 35 P3"; commit_all P3
echo "c 1" >c.c; commit_all P4
src=$(pwd)

# fast: the last run went without a rebase
fast() {
	grep -q ' git replay ' "$tmp/trace.last" ||
		fail "$1: not without a rebase: $(cat "$tmp/trace.last")"
	grep -q ' git rebase ' "$tmp/trace.last" &&
		fail "$1: a rebase ran"
	return 0
}
printf 'l 30 edited\n' >"$tmp/edited"
# an editor that writes the subject above the template, which stays
printf '#!/bin/sh\n{ echo "P2: the x line"; cat "$1"; } >"$1.new" && mv "$1.new" "$1"\n' \
	>"$tmp/neweditor"
chmod +x "$tmp/neweditor"
printf 'l 20 one\nl 20 two\n' >"$tmp/edited2"
dirty='echo "l 1 mine" >c.c && echo staged >>b.c && git add b.c'
# signed off, with a message and in the editor
same_as_rebase "new, signed off" "git config carve.signoff true" \
	move HEAD~2 a.c o30,n30 --new-after HEAD~3 -m "P2: x"
same_as_rebase "new, signed off, editor" \
	"git config carve.signoff true && GIT_EDITOR=$tmp/neweditor &&
	export GIT_EDITOR" move HEAD~2 a.c o30,n30 --new-after HEAD~1

# defer by the rebase refuses changes of yours
same_as_rebase "defer" : defer HEAD~2 a.c n30 -m "P2: x"
same_as_rebase "defer after" : defer HEAD~2 a.c n30 --after HEAD~1 -m "P2: x"
same_as_rebase "defer, editor" \
	"GIT_EDITOR=$tmp/neweditor && export GIT_EDITOR" defer HEAD~2 a.c n30

for setup in : "$dirty"; do
	same_as_rebase "drop ($setup)" "$setup" drop HEAD~2 a.c o30,n30
	same_as_rebase "out ($setup)" "$setup" move HEAD~2 a.c o30,n30 --out
	same_as_rebase "into older ($setup)" "$setup" move HEAD~2 a.c o30,n30 --into HEAD~3
	same_as_rebase "into newer ($setup)" "$setup" move HEAD~2 a.c o30,n30 --into HEAD~1
	same_as_rebase "edit ($setup)" "$setup" edit HEAD~2 a.c n30 "$tmp/edited"
	same_as_rebase "edit more lines ($setup)" "$setup" \
		edit HEAD~2 a.c n20 "$tmp/edited2"
	for d in HEAD~3 HEAD~2 HEAD~1 HEAD; do
		same_as_rebase "new after $d ($setup)" "$setup" \
			move HEAD~2 a.c o30,n30 --new-after $d -m "P2: x"
	done
	# in the editor, which the rebase opens on the same template
	for d in HEAD~3 HEAD~1; do
		same_as_rebase "new after $d, editor ($setup)" \
			"$setup && GIT_EDITOR=$tmp/neweditor && export GIT_EDITOR" \
			move HEAD~2 a.c o30,n30 --new-after $d
	done
done

# each of those went without a rebase
cd "$tmp" && rm -rf one && cp -R "$src" one && cd one || fail cd
for args in "drop HEAD~2 a.c o30,n30" "move HEAD~2 a.c o20,n20 --out" \
	"move HEAD~2 a.c o20,n20 --into HEAD~3" \
	"move HEAD~2 a.c o20,n20 --into HEAD~1" \
	"edit HEAD~2 a.c n30 $tmp/edited" \
	"move HEAD~2 a.c o20,n20 --new-after HEAD~3 -m new" \
	"move HEAD~2 a.c o20,n20 --new-after HEAD~1 -m new"; do
	: >"$tmp/trace.last"
	# shellcheck disable=SC2086
	env GIT_CARVE_TRACE="$tmp/trace.last" "$CARVE_CLI" $args >/dev/null ||
		fail "$args"
	fast "$args"
	cd "$tmp" && rm -rf one && cp -R "$src" one && cd one || fail cd
done

# a file marked intent-to-add stays so, which git stash create refuses
echo new >new.c
git add -N new.c
"$CARVE_CLI" drop HEAD~2 a.c o30,n30 >/dev/null || fail "drop with intent-to-add"
grep -q 'P2x' a.c && fail "intent-to-add: the line is still in a.c"
[ "$(git status --porcelain new.c)" = " A new.c" ] ||
	fail "intent-to-add: $(git status --porcelain new.c)"

# your edit of the file it changes: the rebase does it, your edit kept
cd "$tmp" && rm -rf one && cp -R "$src" one && cd one || fail cd
echo tail >>a.c
: >"$tmp/trace.last"
env GIT_CARVE_TRACE="$tmp/trace.last" "$CARVE_CLI" drop HEAD~2 a.c o30,n30 \
	>/dev/null || fail "drop with a.c edited"
grep -q ' git rebase ' "$tmp/trace.last" || fail "a.c edited: no rebase"
grep -q 'P2x' a.c && fail "a.c edited: the line is still there"
[ "$(tail -1 a.c)" = tail ] || fail "a.c edited: your edit lost"

# a post-rewrite hook runs and notes follow their commits, by the rebase
cd "$tmp" && rm -rf one && cp -R "$src" one && cd one || fail cd
mkdir -p hooks
printf '#!/bin/sh\ncat >"%s/rewritten"\n' "$tmp" >hooks/post-rewrite
chmod +x hooks/post-rewrite
git config core.hooksPath hooks
"$CARVE_CLI" drop HEAD~2 a.c o30,n30 >/dev/null || fail "drop with a hook"
[ -s "$tmp/rewritten" ] || fail "the post-rewrite hook did not run"
cd "$tmp" && rm -rf one && cp -R "$src" one && cd one || fail cd
git notes add -m "a note" HEAD~1
git config notes.rewriteRef refs/notes/commits
"$CARVE_CLI" drop HEAD~2 a.c o30,n30 >/dev/null || fail "drop with notes"
[ "$(git notes show HEAD~1 2>/dev/null)" = "a note" ] ||
	fail "the note stayed on the old commit"
exit 0
