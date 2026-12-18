#!/bin/sh
# SPDX-License-Identifier: MIT
# A yes holds for the repository its question was asked about.
# git-carve-serve sends HEAD, its branch and the index stamp with the
# question (again), and a request that brings them back refuses with
# nothing done when one changed since: a commit, a switch of branch or a
# staging from elsewhere while the question was open would otherwise have
# the rewrite go on with something the question never named. With all as
# they were the yes goes ahead as before. An index without its checksum
# (index.skipHash) is told by the file itself.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo

printf '1\n2\n3\n' >a
echo x >b
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
printf '1\nTWO\n3\n' >a
commit_all "drv: two"
two=$(git rev-parse HEAD)
echo y >b
commit_all "drv: b"
printf '1\nTWO\nTHREE\n' >a

hello='{"op":"hello","asks":true}'
req="{\"op\":\"fixup-to\",\"commit\":\"$two\",\"paths\":[\"a\"],\"sels\":[\"o3,n3\"]"
# ask_at <n>: the question, n commits rewritten, the fields of its again
# in $again and the HEAD it was asked at in $asked_at
ask_at() {
	printf '%s\n%s}\n' "$hello" "$req" | "$SERVE" 2>"$tmp/err" |
		sed 1d >"$tmp/out" || fail "git-carve-serve: $(cat "$tmp/err")"
	has 1 '"ask":"Move 2 lines of a into '
	has 1 "? $1 commits get new ids\""
	again=$(sed -n 's/.*"again":{\([^}]*\)}.*/\1/p' "$tmp/out")
	asked_at=$(echo "$again" | sed -n 's/.*"head":"\([0-9a-f]*\)".*/\1/p')
	assert_eq "$asked_at" "$(git rev-parse HEAD)"
	branch=$(git symbolic-ref -q --short HEAD || :)
	stamp=$(echo "$again" | sed -n 's/.*"index":"\([^"]*\)".*/\1/p')
	assert_eq "$again" "\"yes\":true,\"head\":\"$asked_at\",\"branch\":\"$branch\",\"index\":\"$stamp\""
}
# answer_yes [<field>]: the request with the fields of again, or with
# field (as "head":"...") in place of the one of its name
answer_yes() {
	_f=$again
	if [ -n "${1:-}" ]; then
		_k=${1%%:*}
		_f=$(echo "$again" | sed "s/,$_k:\"[^\"]*\"//"),$1
	fi
	printf '%s\n%s,%s}\n' "$hello" "$req" "$_f" |
		"$SERVE" 2>"$tmp/err" | sed 1d >"$tmp/out" ||
		fail "git-carve-serve: $(cat "$tmp/err")"
}

# HEAD moved while the question was open: refused, nothing done
ask_at 2
echo z >b
git add b
git commit -q -m "drv: elsewhere"
before=$(state)
undos=$(undo_count)
answer_yes
has 1 '"ok":false'
has 1 '"err":"HEAD moved while the question was open: nothing done, look again and ask again"'
assert_eq "$(state)" "$before"
assert_eq "$(undo_count)" "$undos"

# asked again, with the commit from elsewhere: a head that is not a
# full commit id refuses with nothing done
ask_at 3
for bad in "\"${asked_at%????}\"" 7 "[\"$asked_at\"]" '""' \
	"\"$(echo "$asked_at" | tr a-f A-F)\""; do
	answer_yes "\"head\":$bad"
	has 1 '"err":"\"head\" takes the full id of a commit, as again has it"'
	assert_eq "$(state)" "$before"
done

# a branch or an index that is no such thing refuses with nothing done
for bad in '["main"]' '"a\tb"'; do
	answer_yes "\"branch\":$bad"
	has 1 '"err":"\"branch\" takes '
	assert_eq "$(state)" "$before"
done
for bad in '"x"' "\"${stamp%-*}\"" "\"$(echo "$stamp" | tr a-f A-F)\"" \
	"\"${stamp}x\"" "\"${stamp%-*}-\"" '["x"]'; do
	answer_yes "\"index\":$bad"
	has 1 '"err":"\"index\" takes '
	assert_eq "$(state)" "$before"
done

# HEAD went to another branch at the same commit: refused, both branches
# where they were
git switch -q -c other
before=$(state)
tips=$(git for-each-ref --format='%(refname) %(objectname)' refs/heads)
answer_yes
has 1 '"err":"HEAD went to another branch while the question was open: nothing done, look again and ask again"'
assert_eq "$(state)" "$before"
assert_eq "$(git for-each-ref --format='%(refname) %(objectname)' refs/heads)" "$tips"
git switch -q main

# another git staged a file: refused, the file still staged
echo u >unrelated
git add unrelated
before=$(state)
answer_yes
has 1 '"err":"the index changed while the question was open: nothing done, look again and ask again"'
assert_eq "$(state)" "$before"
assert_eq "$(undo_count)" "$undos"
git rm -q --cached unrelated
rm unrelated

# the same with an index without its checksum, where this git writes one
if index_setup skiphash; then
	ask_at 3
	case $stamp in file:*) ;; *) fail "the index without a checksum: $stamp" ;; esac
	echo u >unrelated
	git add unrelated
	before=$(state)
	answer_yes
	has 1 '"err":"the index changed while the question was open: nothing done, look again and ask again"'
	assert_eq "$(state)" "$before"
	assert_eq "$(undo_count)" "$undos"
	git rm -q --cached unrelated
	rm unrelated
else
	echo "skiphash: not in $(git version)"
fi

# a detached HEAD is asked about as such, and a branch then refuses
git switch -q --detach
ask_at 3
git switch -q main
answer_yes
has 1 '"err":"HEAD went to another branch while the question was open'
ask_at 3

# the yes goes ahead
answer_yes
has 1 '"ok":true'
assert_eq "$(git log -1 --format=%s HEAD~2)" "drv: two"
git show HEAD~2:a | grep -q THREE || fail "not moved: $(git show HEAD~2:a)"
assert_eq "$(git log -1 --format=%s HEAD)" "drv: elsewhere"
exit 0
