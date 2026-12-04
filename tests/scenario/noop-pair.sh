#!/bin/sh
# SPDX-License-Identifier: MIT
# Lines whose taking out changes nothing. A last line without a newline
# paired with the same line that gets one for a line added after it reads
# the same without the pair. drop, move out, move into another commit and
# a new commit after it refuse that before anything changes, from the CLI
# and from git-carve-serve, as defer does. A new commit before it is a
# change of its own (the newline alone), and carving it there works.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

printf 'a\nb' >n.txt
commit_all "n: base"
echo o >o.txt
commit_all "o: add"
printf 'a\nb\nx y' >n.txt
commit_all "n: x y"
tip=$(git rev-parse HEAD)
before=$(state)

# nothing_changed <what>: the refusal says so and left everything as it was
nothing_changed() {
	grep -q "changes nothing" "$1" ||
		fail "$2: refused for another reason: $(cat "$1")"
	[ "$(state)" = "$before" ] || fail "$2: the repository changed"
	carve status | grep -q "nothing in progress" ||
		fail "$2: left in progress: $(carve status)"
	[ "$(carve undo --list | wc -l | tr -d ' ')" = 0 ] ||
		fail "$2: an undo entry for nothing"
}

for how in "--out" "--into HEAD~1" "--new-after HEAD -m new"; do
	# shellcheck disable=SC2086
	must_fail carve move HEAD n.txt o2,n2 $how
	nothing_changed "$tmp/must_fail.out" "move $how"
done
must_fail carve drop HEAD n.txt o2,n2
nothing_changed "$tmp/must_fail.out" drop

# the same from git-carve-serve
serve_one "{\"op\":\"drop\",\"commit\":\"$tip\",\"paths\":[\"n.txt\"],\"sels\":[\"o2,n2\"]}"
has 1 '"ok":false'
answer 1 >"$tmp/answer"
nothing_changed "$tmp/answer" "serve drop"
serve_one "{\"op\":\"move\",\"how\":\"into\",\"commit\":\"$tip\",\"dest\":\"$(git rev-parse HEAD~1)\",\"path\":\"n.txt\",\"sel\":\"o2,n2\"}"
has 1 '"ok":false'
answer 1 >"$tmp/answer"
nothing_changed "$tmp/answer" "serve move"

# a new commit before it gets the newline, and the tip stays
carve move HEAD n.txt o2,n2 --new-after HEAD~1 -m "n: end b" >/dev/null ||
	fail "carve before"
[ "$(tree_of HEAD)" = "$(tree_of "$tip")" ] || fail "the tip changed"
[ "$(git show HEAD~1:n.txt)" = "$(printf 'a\nb\n')" ] ||
	fail "the new commit: $(git show HEAD~1:n.txt | od -c)"
exit 0
