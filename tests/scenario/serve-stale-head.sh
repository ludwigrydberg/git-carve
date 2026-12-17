#!/bin/sh
# SPDX-License-Identifier: MIT
# A yes holds for the HEAD its question was asked at. git-carve-serve
# sends that HEAD with the question (again), and a request that brings it
# back refuses with nothing done when HEAD moved since: a commit from
# elsewhere while the question was open would otherwise have the rewrite
# go on with commits the question never named. With HEAD where it was
# the yes goes ahead as before.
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
# ask_at <n>: the question, n commits rewritten, and the HEAD it was asked
# at in $asked_at
ask_at() {
	printf '%s\n%s}\n' "$hello" "$req" | "$SERVE" 2>"$tmp/err" |
		sed 1d >"$tmp/out" || fail "git-carve-serve: $(cat "$tmp/err")"
	has 1 '"ask":"Move 2 lines of a into '
	has 1 "? $1 commits get new ids\""
	asked_at=$(sed -n 's/.*"again":{"yes":true,"head":"\([0-9a-f]*\)"}.*/\1/p' "$tmp/out")
	assert_eq "$asked_at" "$(git rev-parse HEAD)"
}
# answer_yes [<head field>]: the request again with the fields of again
answer_yes() {
	printf '%s\n%s,"yes":true,"head":%s}\n' "$hello" "$req" \
		"${1:-\"$asked_at\"}" |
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
	answer_yes "$bad"
	has 1 '"err":"\"head\" takes the full id of a commit, as again has it"'
	assert_eq "$(state)" "$before"
done

# the yes goes ahead
answer_yes
has 1 '"ok":true'
assert_eq "$(git log -1 --format=%s HEAD~2)" "drv: two"
git show HEAD~2:a | grep -q THREE || fail "not moved: $(git show HEAD~2:a)"
assert_eq "$(git log -1 --format=%s HEAD)" "drv: elsewhere"
exit 0
