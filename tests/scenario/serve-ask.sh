#!/bin/sh
# SPDX-License-Identifier: MIT
# git-carve-serve asks what the TUI asks, with its words (ops/ask.h), for
# an editor that says in hello that it asks: a request without yes that
# needs a question is answered with it and changes nothing, and again
# with yes it runs. Without asks in hello nothing is asked. undo that
# things moved on since refuses asks to force, and a move that conflicts
# with a later commit asks to resolve it, its no request giving it up. A
# resolution to another tree than the series should make stops continue
# every time, and only yes at its question keeps it.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo

i=1; while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
edit "l 10" "l 10 P1"; commit_all P1
edit "l 20" "l 20 P2"; edit "l 30" "l 30 P2x"; commit_all P2
edit "l 30 P2x" "l 30 P4"; commit_all P4

# serve_asking <requests...>: the answers of a server told that the editor asks,
# one per line after hello's, in $tmp/out
serve_asking() {
	{ echo '{"op":"hello","asks":true}'; printf '%s\n' "$@"; } |
		"$SERVE" 2>"$tmp/err" | sed 1d >"$tmp/out" ||
		fail "git-carve-serve: $(cat "$tmp/err")"
}
head=$(git rev-parse HEAD)
short=$(git log -1 --format=%h)

# split: asked, nothing done, then done with yes
serve_asking '{"op":"split"}'
has 1 '"ok":false'
has 1 "\"ask\":\"Split HEAD $short \\\"P4\\\"?\""
has 1 '"again":{"yes":true}'
[ "$(git rev-parse HEAD)" = "$head" ] || fail "split before the answer"
# an editor that does not ask is not asked
printf '{"op":"split"}\n{"op":"split-abort"}\n' | "$SERVE" >"$tmp/out" 2>"$tmp/err"
has 1 '"ok":true'
has 2 '"ok":true'
serve_asking '{"op":"split","yes":true}' '{"op":"split-abort"}' '{"op":"split-abort","yes":true}'
has 1 '"ok":true'
has 2 "\"ask\":\"Abort the split and restore $short?\""
has 3 '"msg":"split aborted"'
[ "$(git rev-parse HEAD)" = "$head" ] || fail "abort did not restore HEAD"

# an older commit, and the questions on files and lines
serve_asking "{\"op\":\"split\",\"commit\":\"$(git rev-parse HEAD~1)\"}"
has 1 "(the commits above it are replayed when it is finished)?"
edit "l 5" "l 5 W"
echo n >n.c
serve_asking '{"op":"discard","paths":["a.c"],"sels":["o5,n5"]}' \
	'{"op":"discard-file","paths":["a.c"]}' \
	'{"op":"remove","paths":["a.c"]}' \
	'{"op":"ignore","paths":["n.c"]}' \
	'{"op":"drop","commit":"HEAD","paths":["a.c"],"sels":["n30"]}'
has 1 '"ask":"Discard 2 changed lines from the work tree? ({undo} undoes it)"'
has 1 '"declined":"not discarded"'
has 2 '"ask":"Discard all unstaged changes of a.c? ({undo} undoes it)"'
has 3 '"ask":"Delete a.c and stage its deletion? ({undo} undoes it)"'
has 4 '"ask":"Add /n.c to .git/info/exclude?"'
has 4 '"declined":"not ignored"'
has 5 '"ask":"Drop the line from the commit (and the work tree)? ({undo} undoes it)"'
grep -q '^l 5 W$' a.c || fail "discarded before the answer"
[ -e n.c ] && ! grep -q n.c .git/info/exclude 2>/dev/null || fail "ignored before the answer"
serve_asking '{"op":"discard","paths":["a.c"],"sels":["o5,n5"],"yes":true}'
has 1 '"ok":true'
grep -q '^l 5 W$' a.c && fail "not discarded with yes"
rm n.c

# more than 100 files
i=0; while [ $i -le 100 ]; do echo $i >u$i.t; i=$((i + 1)); done
paths=$(i=0; while [ $i -le 100 ]; do printf '%s"u%d.t"' "$([ $i = 0 ] || echo ,)" $i; i=$((i + 1)); done)
serve_asking "{\"op\":\"stage-file\",\"paths\":[$paths],\"filtered\":true}"
has 1 '"ask":"Stage 101 files that match the filter?"'
has 1 '"declined":"nothing staged"'
[ -z "$(git diff --cached --name-only)" ] || fail "staged before the answer"
i=0; while [ $i -le 100 ]; do rm u$i.t; i=$((i + 1)); done

# undo when the index moved on since: asked after the refusal, force on yes
printf 'l\n' >g.t
edit "l 6" "l 6 U"
serve_asking '{"op":"stage-file","paths":["a.c"]}'
git add g.t
serve_asking '{"op":"undo"}'
has 1 '"ask":"'
has 1 'Undo anyway?"'
has 1 '"again":{"force":true}'
has 1 '"declined":"not undone"'
git diff --cached --name-only | grep -q '^a.c$' || fail "undone before the answer"
serve_asking '{"op":"undo","force":true}'
has 1 '"ok":true'
git reset -q
rm g.t
git checkout -q a.c

# a move that conflicts with a later commit: asked after it stopped, and
# its no request gives it up
serve_asking "{\"op\":\"move\",\"commit\":\"$(git rev-parse HEAD~1)\",\"how\":\"out\",\"path\":\"a.c\",\"sel\":\"o30,n30\"}"
has 1 '"stopped":true'
has 1 '"ask":"The change conflicts with a commit of the series. Resolve it now? (n: give it up, nothing changes)"'
has 1 '"no":{"op":"abort","yes":true}'
has 1 '"kept":"resolve the conflict, stage it, then {finish} goes on ({abort} gives up)"'
has 1 '"declined":"given up: nothing changed"'
serve_asking '{"op":"abort","yes":true}'
has 1 '"ok":true'
[ "$(git rev-parse HEAD)" = "$head" ] || fail "the move was not given up"
# a resolution to another tree: continue stops, then asks each time, and
# only yes keeps it
new_repo keep
printf 'l1\nl2\nl3\n' >f.c
commit_all C1
printf 'l1\nL2 typo\nl3\n' >f.c
commit_all C2
printf 'l1\nL2 typo\nL3 changed\n' >f.c
commit_all C3
printf 'l1\nL2 again\nL3 changed\n' >f.c
must_fail carve fixup-to HEAD~1 f.c o2,n2
printf 'l1\nL2 again\nL3 other\n' >f.c
git add f.c
serve_asking '{"op":"continue"}' '{"op":"continue"}' '{"op":"continue"}'
stopped=$(git rev-parse HEAD)
has 1 '"ok":false'
has 1 'the series differs from what it should make in f.c (git diff '
has 1 ' HEAD shows how). {abort} goes back to the series before it, {keep} keeps it'
for n in 2 3; do
	has $n '"ok":false'
	has $n '"ask":"keep HEAD as you resolved it, though the series differs from what it should make in f.c?"'
	has $n '"again":{"yes":true}'
	has $n '"declined":"not kept: {abort} goes back to the series before it"'
done
carve status | grep -q '^FIXUP-TO' || fail "keep: stopped no more: $(carve status)"
# an editor that does not ask keeps nothing on continue either
printf '{"op":"continue"}\n' | "$SERVE" >"$tmp/out" 2>"$tmp/err"
has 1 '"ok":false'
has 1 'the series differs from what it should make in f.c'
serve_asking '{"op":"continue","yes":true}'
has 1 '"ok":true'
has 1 'kept as you chose'
[ "$(git rev-parse HEAD)" = "$stopped" ] || fail "keep: HEAD moved"
carve status | grep -q 'nothing in progress' || fail "keep: $(carve status)"
git show HEAD:f.c | grep -q '^L3 other$' || fail "keep: not kept: $(git show HEAD:f.c)"
exit 0
