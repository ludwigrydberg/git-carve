#!/bin/sh
# SPDX-License-Identifier: MIT
# drop-commit and move-commit through git-carve-serve: the question names
# what happens and shows the series as it will be, the yes rewrites with
# one undo entry, no changes nothing, a move to where the commit is says
# so without a question, and a stop on a conflict says how to go on.
# Undo inside a move after its continue is refused and names abort.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo

echo root >root.c
commit_all root
git tag v0
for x in A B C D; do
	echo "$x" >"$x.c"
	commit_all "$x"
done
A=$(git rev-parse HEAD~3)
B=$(git rev-parse HEAD~2)
C=$(git rev-parse HEAD~1)
tip=$(git rev-parse HEAD)
hello='{"op":"hello","asks":true}'

# one <request>: its answer into $tmp/out, again's fields in $again
one() {
	printf '%s\n%s\n' "$hello" "$1" | "$SERVE" 2>"$tmp/err" | sed 1d \
		>"$tmp/out" || fail "git-carve-serve: $(cat "$tmp/err")"
	again=$(sed -n 's/.*"again":{\([^}]*\)}.*/\1/p' "$tmp/out")
}
# yes <request without its closing brace>
yes_to() {
	one "$1}"
	[ -n "$again" ] || fail "no question: $(cat "$tmp/out")"
	printf '%s\n%s,%s}\n' "$hello" "$1" "$again" | "$SERVE" 2>"$tmp/err" |
		sed 1d >"$tmp/out" || fail "git-carve-serve: $(cat "$tmp/err")"
}

# asked: the subjects the question in $tmp/out shows newest first, without
# the dropped one
asked() {
	grep -oE '\\n[ *] [0-9a-f]{7} [A-D]' "$tmp/out" | cut -c13- | tr '\n' ' '
}
# made <subjects>: whether the series starts with them now
made() {
	_n=$(echo "$1" | wc -w)
	[ "$(git log --format=%s -n "$_n" | tr '\n' ' ')" = "$1" ]
}

move="{\"op\":\"move-commit\",\"commit\":\"$B\",\"onto\":\"$C\""
one "$move}"
has 1 "\"ask\":\"Move ${B%"${B#???????}"} \\\"B\\\" on top of"
has 1 '? 3 commits get new ids, the series then:'
has 1 '* '
# the list ends with the commit it all sits on
has 1 "\\n  ${A%"${A#???????}"} A\""
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "the question moved it"
want=$(asked)
[ "$want" = "D B C A " ] || fail "move preview: $want"
# no: nothing changes
printf '%s\n%s,"yes":false}\n' "$hello" "$move" | "$SERVE" >/dev/null 2>&1
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "no moved it"
yes_to "$move"
has 1 '"msg":"moved '
made "$want" || fail "moved: $(git log --format=%s v0..HEAD) not $want"
[ "$(git log --format=%s v0..HEAD | tr '\n' ' ')" = "D B C A " ] ||
	fail "moved: $(git log --format=%s v0..HEAD)"
carve undo --list | head -1 | grep -q 'move-commit' || fail "undo entry"

# where it is: said, no question, nothing done
here=$(git rev-parse HEAD)
one "{\"op\":\"move-commit\",\"commit\":\"HEAD\",\"onto\":\"HEAD~1\"}"
[ -z "$again" ] || fail "asked about a no-op"
has 1 'there already'
[ "$(git rev-parse HEAD)" = "$here" ] || fail "no-op moved"

# drop: the question, then the commit and its file gone, undo brings both
drop="{\"op\":\"drop-commit\",\"commit\":\"HEAD~1\""
one "$drop}"
has 1 '"ask":"Drop '
has 1 '1 commit gets a new id, '
has 1 '- '
want=$(asked)
[ "$want" = "D C " ] || fail "drop preview: $want"
yes_to "$drop"
has 1 '"msg":"dropped '
made "$want" || fail "dropped: $(git log --format=%s v0..HEAD) not $want"
[ -e B.c ] && fail "B.c stays"
carve undo >/dev/null || fail undo
[ "$(git rev-parse HEAD)" = "$here" ] || fail "undo: HEAD"
[ "$(cat B.c)" = B ] || fail "undo: B.c"

# a drop that leaves a later commit empty names it, and it goes too
echo e >e.c
commit_all E
git rm -q e.c
git commit -q -m G
G=$(git rev-parse --short=7 HEAD)
one "{\"op\":\"drop-commit\",\"commit\":\"HEAD~1\"}"
if git_can merge-tree-stream; then
	has 1 "No commit gets a new id, $G \\\"G\\\" is left empty and goes too"
	has 1 "\\n- $G G"
else
	has 1 '1 commit gets a new id, a later commit may be left empty and go too'
fi
yes_to "{\"op\":\"drop-commit\",\"commit\":\"HEAD~1\""
has 1 '; 1 commit left empty went too'
[ "$(git rev-parse HEAD)" = "$here" ] || fail "emptied: $(git log --format=%s v0..HEAD)"

# a move that stops twice: undo after the continue takes nothing back
# and names the abort, which takes back all of it
printf 'a\n' >f.c
commit_all F
printf 'a\nb\n' >f.c
commit_all P
printf 'A\nb\n' >f.c
commit_all Q
before=$(git rev-parse HEAD)
yes_to "{\"op\":\"move-commit\",\"commit\":\"HEAD\",\"onto\":\"HEAD~2\""
has 1 'conflict'
printf 'A\n' >f.c
git add f.c
one '{"op":"continue"}'
has 1 'conflict'
one '{"op":"undo"}'
has 1 '"ok":false'
has 1 '{abort}'
carve status | grep -q '^MOVE COMMIT' || fail "the undo ended the move: $(carve status)"
yes_to '{"op":"abort"'
[ "$(git rev-parse HEAD)" = "$before" ] || fail "abort after the refused undo"

# a refusal: not of the series, no question
one "{\"op\":\"drop-commit\",\"commit\":\"v0\"}"
[ -z "$again" ] || fail "asked about a refusal"
has 1 'not a commit of the series'
exit 0
