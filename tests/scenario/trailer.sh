#!/bin/sh
# SPDX-License-Identifier: MIT
# trailer adds a trailer of the menu's kinds to the message being written
# or to commits of the branch, in one rewrite that only changes their
# messages and that undo takes back. A Co-developed-by goes right before
# the person's Signed-off-by, or with it at the end. Fixes cites a commit
# as the kernel does. A trailer already there is not added again.
# trailer-tidy puts the block in order, --dry-run shows it first.
# trailer-people lists the people of the history's trailers, the most
# frequent first.
. "$(dirname "$0")/../lib.sh"
new_repo

printf 'base\n' >base.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
printf 'a\n' >a.c
git add a.c
git commit -q -F - <<'MSG'
drv: add a

Reviewed-by: Ann <ann@x>
Signed-off-by: Bo <bo@x>
MSG
printf 'b\n' >b.c
git add b.c
git commit -q -s -m "drv: add b"
printf 'c\n' >c.c
git add c.c
git commit -q -m "drv: add c

Reviewed-by: Ann <ann@x>"
printf 'dirty\n' >>a.c
tip=$(git rev-parse HEAD)
trees=$(git log --format=%T up..HEAD)

# two commits at once, the one between keeps its id
out=$(carve trailer -v "Cy <cy@x>" Tested-by HEAD HEAD~2) ||
	fail "trailer: $out"
assert_eq "$out" "added to 2 commits: Tested-by: Cy <cy@x> (out of order now: tidy the trailers from the trailer menu)"
assert_eq "$(git log --format=%T up..HEAD)" "$trees"
assert_eq "$(git log -1 --format=%B HEAD~2)" "drv: add a

Reviewed-by: Ann <ann@x>
Signed-off-by: Bo <bo@x>
Tested-by: Cy <cy@x>"
assert_eq "$(git log -1 --format=%B HEAD~1)" "drv: add b

Signed-off-by: T <t@t>"
assert_eq "$(cat a.c)" "a
dirty"
# there already
out=$(carve trailer -v "Cy <cy@x>" Tested-by HEAD) || fail "again: $out"
assert_eq "$out" "the commit has it already"
carve undo >/dev/null || fail "undo"
assert_eq "$(git rev-parse HEAD)" "$tip"

# Co-developed-by before the person's Signed-off-by, else both at the end
out=$(carve trailer -v "Bo <bo@x>" co-developed-by HEAD~2 HEAD) ||
	fail "co-developed: $out"
assert_eq "$(git log -1 --format=%B HEAD~2 | sed "/^$/d" | tail -n 3)" "Reviewed-by: Ann <ann@x>
Co-developed-by: Bo <bo@x>
Signed-off-by: Bo <bo@x>"
assert_eq "$(git log -1 --format=%B HEAD | sed "/^$/d" | tail -n 3)" "Reviewed-by: Ann <ann@x>
Co-developed-by: Bo <bo@x>
Signed-off-by: Bo <bo@x>"
carve undo >/dev/null || fail "undo co-developed"

# someone else's Signed-off-by after the chain there, which stays
out=$(carve trailer -v "Dee <dee@x>" signed-off-by HEAD~1) ||
	fail "sign-off of someone else: $out"
assert_eq "$(git log -1 --format=%B HEAD~1)" "drv: add b

Signed-off-by: T <t@t>
Signed-off-by: Dee <dee@x>"
carve undo >/dev/null || fail "undo the sign-off of someone else"
assert_eq "$(git rev-parse HEAD)" "$tip"

# Fixes and your sign-off on the message being written
carve trailer -v "$(git rev-parse HEAD~1)" --draft Fixes >/dev/null ||
	fail "fixes"
carve trailer --draft Signed-off-by >/dev/null || fail "draft sign-off"
assert_eq "$(cat "$(git rev-parse --git-path CARVE_MESSAGE)")" "
Fixes: $(git rev-parse HEAD~1 | cut -c1-12) (\"drv: add b\")
Signed-off-by: T <t@t>"

# refusals
carve trailer -v "x" Nonsense HEAD 2>"$tmp/err" && fail "an unknown kind"
grep -q "no trailer 'Nonsense'" "$tmp/err" || fail "kind: $(cat "$tmp/err")"
carve trailer Reviewed-by HEAD 2>"$tmp/err" && fail "no value"
grep -q "needs a value" "$tmp/err" || fail "value: $(cat "$tmp/err")"
# a person is Name <local@domain>, from the CLI and serve too
for bad in "<@>" "Ann <@x>" "Ann <ann@>" "<ann@x>" "Ann <a@b@c>"; do
	carve trailer -v "$bad" Reviewed-by HEAD 2>"$tmp/err" &&
		fail "took $bad"
	assert_eq "$(cat "$tmp/err")" "git-carve-cli: Reviewed-by takes Name <email>, not '$bad'"
done
assert_eq "$(git rev-parse HEAD)" "$tip"
carve trailer -v "Cy <cy@x>" Acked-by up 2>"$tmp/err" &&
	fail "the root commit"
git branch -q side "$(git commit-tree -p up -m side 'up^{tree}')"
carve trailer -v "Cy <cy@x>" Acked-by side 2>"$tmp/err" &&
	fail "a commit of another branch"
grep -q "not a commit of HEAD's first parents\|not on one line" "$tmp/err" ||
	fail "other branch: $(cat "$tmp/err")"

# tidy: shown first with --dry-run, then the kernel's order, your
# Signed-off-by last and Change-Id after it, in one rewrite undo takes back
git commit -q --allow-empty -F - <<'MSG'
drv: untidy

Change-Id: I0123
Signed-off-by: T <t@t>
Acked-by: Ann <ann@x>
Acked-by: Ann <ann@x>
Fixes: 0123456789ab ("old")
MSG
untidy=$(git rev-parse HEAD)
out=$(carve trailer-tidy --dry-run HEAD HEAD~1) || fail "dry run: $out"
assert_eq "$out" "$(git rev-parse --short=7 HEAD) drv: untidy
    Fixes: 0123456789ab (\"old\")
    Acked-by: Ann <ann@x>
    Signed-off-by: T <t@t>
    Change-Id: I0123
tidies the trailers of 1 commit"
assert_eq "$(git rev-parse HEAD)" "$untidy"
out=$(carve trailer-tidy HEAD) || fail "tidy: $out"
assert_eq "$out" "tidied the trailers of 1 commit"
assert_eq "$(git log -1 --format=%B)" "drv: untidy

Fixes: 0123456789ab (\"old\")
Acked-by: Ann <ann@x>
Signed-off-by: T <t@t>
Change-Id: I0123"
out=$(carve trailer-tidy HEAD) || fail "tidy again: $out"
assert_eq "$out" "the trailers of the commit are tidy"
carve undo >/dev/null || fail "undo tidy"
assert_eq "$(git rev-parse HEAD)" "$untidy"
# an order of one's own
git config carve.trailerOrder "Acked-by,*"
carve trailer-tidy HEAD >/dev/null || fail "tidy with an order"
assert_eq "$(git log -1 --format=%B | sed -n 3,4p)" "Acked-by: Ann <ann@x>
Fixes: 0123456789ab (\"old\")"
git config --unset carve.trailerOrder
# the message being written
printf 'msg\n\nSigned-off-by: T <t@t>\nReviewed-by: R <r@r>\n' \
	>"$(git rev-parse --git-path CARVE_MESSAGE)"
out=$(carve trailer-tidy --draft) || fail "tidy draft: $out"
assert_eq "$out" "tidied the trailers"
assert_eq "$(cat "$(git rev-parse --git-path CARVE_MESSAGE)")" "msg

Reviewed-by: R <r@r>
Signed-off-by: T <t@t>"

# the people, you first and once though the history names you, then Ann
# most often, then the others by count and name
assert_eq "$(carve trailer-people)" "T <t@t>  (you)
Ann <ann@x>
Bo <bo@x>"
# your email matches whatever the case and the name the history gives it
out=$(GIT_COMMITTER_NAME="Tee Tee" GIT_COMMITTER_EMAIL=T@T \
	"$CARVE_CLI" trailer-people) || fail "people as Tee: $out"
assert_eq "$out" "Tee Tee <T@T>  (you)
Ann <ann@x>
Bo <bo@x>"
# without a name and an email set nobody is you and git var is not asked
out=$(env -u GIT_COMMITTER_NAME -u GIT_COMMITTER_EMAIL -u EMAIL \
	GIT_CARVE_TRACE="$tmp/trace" "$CARVE_CLI" trailer-people) ||
	fail "people without you: $out"
assert_eq "$out" "Ann <ann@x>
T <t@t>
Bo <bo@x>"
grep -q ' var ' "$tmp/trace" && fail "git var asked: $(cat "$tmp/trace")"
exit 0
