#!/bin/sh
# SPDX-License-Identifier: MIT
# signoff adds your Signed-off-by to every commit of the series that has
# none, at the end of its trailer block or in a new block, and leaves the
# other lines of the messages as they are. The trees stay, the index and
# the work tree too, and undo takes it back. Merges, commit.gpgsign and a
# series without an upstream or a base are refused.
. "$(dirname "$0")/../lib.sh"
new_repo

me="Signed-off-by: T <t@t>"
printf 'base\n' >base.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
printf 'a\n' >a.c
git add a.c
git commit -q -m "drv: add a"
printf 'b\n' >b.c
git add b.c
git commit -q -s -m "drv: add b"
printf 'c\n' >c.c
git add c.c
git commit -q -F - <<'EOF'
drv: add c

Why c.

Acked-by : Someone <s@s>
Reviewed-by: R <r@r>
EOF
printf 'dirty\n' >>a.c
printf 'staged\n' >s.c
git add s.c

tip=$(git rev-parse HEAD)
trees=$(git log --format=%T up..HEAD)
index=$(git write-tree)
b_msg=$(git log -1 --format=%B HEAD~1)

out=$(carve signoff) || fail "signoff: $out"
assert_eq "$out" "signed off 2 commits"
assert_eq "$(git log --format=%T up..HEAD)" "$trees"
assert_eq "$(git write-tree)" "$index"
assert_eq "$(cat a.c)" "a
dirty"
# a: a new block after a blank line
assert_eq "$(git log -1 --format=%B HEAD~2)" "drv: add a

$me"
# b had it: the same message, the same commit content
assert_eq "$(git log -1 --format=%B HEAD~1)" "$b_msg"
# c: at the end of its block, the odd trailer as it was
assert_eq "$(git log -1 --format=%B HEAD)" "drv: add c

Why c.

Acked-by : Someone <s@s>
Reviewed-by: R <r@r>
$me"
assert_eq "$(git log --format=%an%ae%ad up..HEAD)" \
	"$(git log --format=%an%ae%ad up.."$tip")"

# all signed off now
out=$(carve signoff) || fail "signoff again: $out"
assert_eq "$out" "every commit of the series is signed off"

# undo puts the old commits back, the index and the work tree stay
carve undo >/dev/null || fail "undo"
assert_eq "$(git rev-parse HEAD)" "$tip"
assert_eq "$(git write-tree)" "$index"

# a base given: only the commits after it, also on a git without
# merge-tree --stdin, as no merge is needed
out=$(GIT_CARVE_TEST_FLAGS=no-cap-merge-tree-stream carve signoff HEAD~1) ||
	fail "signoff HEAD~1: $out"
assert_eq "$out" "signed off 1 commit"
assert_eq "$(git log -1 --format=%B HEAD~2)" "drv: add a"
carve undo >/dev/null || fail "undo 2"

# commit.gpgsign: the rewrite would drop the signatures
git config commit.gpgsign true
carve signoff 2>"$tmp/err" && fail "signed off with commit.gpgsign"
grep -q "signed with gpg" "$tmp/err" || fail "gpg: $(cat "$tmp/err")"
git config --unset commit.gpgsign

# a merge in the series
git commit -q -m "drv: staged s"
git checkout -q -b side HEAD~1
printf 'side\n' >side.c
git add side.c
git commit -q -m "drv: side"
git checkout -q -
git stash -q
git merge -q --no-ff --no-edit side
git stash pop -q
carve signoff HEAD~3 2>"$tmp/err" && fail "signed off a merge"
grep -q "is a merge" "$tmp/err" || fail "merge: $(cat "$tmp/err")"

# no upstream and no remote: the base is needed
git branch -q --unset-upstream
carve signoff 2>"$tmp/err" && fail "signed off without a base"
grep -q "give the commit the series starts after" "$tmp/err" ||
	fail "no base: $(cat "$tmp/err")"
# the identity as git has it, from the configuration without a git
git checkout -q -f -b ident up
git branch -q --set-upstream-to=up
printf 'i\n' >i.c
git add i.c
git commit -q -m "drv: add i"
for name in ' "Odd, Name." ' "Plain Name"; do
	git config user.name "$name"
	git config user.email " <o@o>; "
	ident=$(env -u GIT_COMMITTER_NAME -u GIT_COMMITTER_EMAIL \
		git var GIT_COMMITTER_IDENT | sed 's/> .*/>/')
	(unset GIT_COMMITTER_NAME GIT_COMMITTER_EMAIL
	 carve signoff >/dev/null) ||
		fail "signoff as $name"
	assert_eq "$(git log -1 --format=%B | grep '^Signed-off-by' | tail -n 1)" \
		"Signed-off-by: $ident"
	carve undo >/dev/null || fail "undo as $name"
done
exit 0
