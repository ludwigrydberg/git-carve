#!/bin/sh
# SPDX-License-Identifier: MIT
# A drop, a move out and a move into an older or a newer commit go without
# a rebase (git replay, git 2.44 and newer) and make the very commits the
# rebase makes: the same ids, as the dates are fixed here, the same index
# and the same files. Changes of yours elsewhere stay, staged, unstaged or
# intent-to-add. Where the files it changes have changes of yours, or a
# later commit conflicts, the rebase does it as before.
. "$(dirname "$0")/../lib.sh"
new_repo

major=$(git version | sed 's/git version \([0-9]*\)\..*/\1/')
minor=$(git version | sed 's/git version [0-9]*\.\([0-9]*\).*/\1/')
[ "$major" -gt 2 ] || [ "$minor" -ge 44 ] || skip "git replay needs git 2.44"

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

# dir_state <dir>: HEAD, the index and the files of a copy
dir_state() {
	(cd "$1" && git rev-parse HEAD && git write-tree &&
		git status --porcelain && cat a.c b.c c.c new.c 2>/dev/null)
}

# both <name> <setup> <carve args...>: the same in a copy without and in
# one with the rebase, which must end alike, the first without a rebase
both() {
	_n=$1 _setup=$2
	shift 2
	rm -rf "$tmp/fast" "$tmp/slow"
	cp -R "$src" "$tmp/fast"
	cp -R "$src" "$tmp/slow"
	(cd "$tmp/fast" && eval "$_setup" &&
		env GIT_CARVE_TRACE="$tmp/trace" "$CARVE_CLI" "$@") \
		>"$tmp/out.fast" 2>&1 || fail "$_n: $(cat "$tmp/out.fast")"
	(cd "$tmp/slow" && eval "$_setup" &&
		env GIT_CARVE_TEST_FLAGS=no-fast-move "$CARVE_CLI" "$@") \
		>"$tmp/out.slow" 2>&1 || fail "$_n, rebase: $(cat "$tmp/out.slow")"
	[ "$(dir_state "$tmp/fast")" = "$(dir_state "$tmp/slow")" ] ||
		fail "$_n: not as the rebase makes it
without: $(dir_state "$tmp/fast")
rebase:  $(dir_state "$tmp/slow")"
	cmp -s "$tmp/out.fast" "$tmp/out.slow" ||
		fail "$_n: says $(cat "$tmp/out.fast"), the rebase $(cat "$tmp/out.slow")"
	rm -f "$tmp/trace"
}

# fast: the last run went without a rebase
fast() {
	grep -q ' git replay ' "$tmp/trace.last" ||
		fail "$1: not without a rebase: $(cat "$tmp/trace.last")"
	grep -q ' git rebase ' "$tmp/trace.last" &&
		fail "$1: a rebase ran"
	return 0
}
dirty='echo "l 1 mine" >c.c && echo staged >>b.c && git add b.c'
for setup in : "$dirty"; do
	both "drop ($setup)" "$setup" drop HEAD~2 a.c o30,n30
	both "out ($setup)" "$setup" move HEAD~2 a.c o30,n30 --out
	both "into older ($setup)" "$setup" move HEAD~2 a.c o30,n30 --into HEAD~3
	both "into newer ($setup)" "$setup" move HEAD~2 a.c o30,n30 --into HEAD~1
done

# each of those went without a rebase
cd "$tmp" && rm -rf one && cp -R "$src" one && cd one || fail cd
for args in "drop HEAD~2 a.c o30,n30" "move HEAD~2 a.c o20,n20 --out" \
	"move HEAD~2 a.c o20,n20 --into HEAD~3" \
	"move HEAD~2 a.c o20,n20 --into HEAD~1"; do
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
