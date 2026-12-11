#!/bin/sh
# SPDX-License-Identifier: MIT
# Gerrit's Change-Id through every path that changes a message, with a
# commit-msg hook that works as Gerrit's does (it keeps an id only when
# git interpret-trailers finds it in the trailer block). Each commit keeps
# its one id. A squash into an older commit and an amend! squashed keep
# the target's id, not the ids of the messages joined to it. A second id
# in a block is a problem the Series pane shows and tidying keeps the
# first.
. "$(dirname "$0")/../lib.sh"
new_repo

cat >.git/hooks/commit-msg <<'H'
#!/bin/sh
head -n1 "$1" | grep -q '^\(fixup\|squash\)! ' && exit 0
if git interpret-trailers --parse <"$1" | grep -q '^Change-Id: '; then
	exit 0
fi
id=$({ git var GIT_COMMITTER_IDENT; cat "$1"; ls -i "$1"; } |
	git hash-object --stdin)
git interpret-trailers --trailer "Change-Id: I$id" <"$1" >"$1.t" &&
	mv "$1.t" "$1"
H
chmod +x .git/hooks/commit-msg
# the editor changes the subject only
cat >"$tmp/editor" <<'E'
#!/bin/sh
sed '1s/$/ x/' "$1" >"$1.n" && mv "$1.n" "$1"
E
chmod +x "$tmp/editor"
export GIT_EDITOR="$tmp/editor"

ids() {
	git log -1 --format=%B "${1:-HEAD}" | grep '^Change-Id: '
}
# same <what> <id> [<commit>]: the commit has that one id still
same() {
	assert_eq "$(ids "$3")" "$2" || fail "$1"
}

echo a >a
git add a
git commit -q -m base
echo b >>a
git commit -q -a -m "drv: b

body"
b=$(ids)
[ -n "$b" ] || fail "the hook gave no id"

git commit -q --amend --no-edit
same "git commit --amend" "$b"
carve reword HEAD >/dev/null || fail "reword"
same "reword in the editor" "$b"
carve reword HEAD -m "$(git log -1 --format=%B)" >/dev/null ||
	fail "reword -m"
same "reword -m" "$b"
echo c >>a
git add a
carve commit --amend >/dev/null || fail "amend"
same "amend" "$b"
echo d >>a
git add a
carve commit --amend -s >/dev/null || fail "amend -s"
same "amend -s" "$b"
carve trailer Reviewed-by -v "R <r@r>" HEAD >/dev/null || fail "trailer"
same "trailer" "$b"
carve trailer-tidy HEAD >/dev/null || fail "tidy"
same "tidy" "$b"
echo e >e
git add e
carve commit -m "drv: e" >/dev/null || fail "commit e"
e=$(ids)
carve reword HEAD~1 >/dev/null || fail "reword an older one"
same "reword an older one" "$b" HEAD~1
same "the commit after it" "$e"

# an amend! squashed keeps the target's id, not the one the hook gave it
echo f >>e
git add e
carve fixup --amend -m "drv: e again" HEAD >/dev/null || fail "amend!"
carve squash >/dev/null || fail "squash"
same "amend! squashed" "$e"
assert_eq "$(git log -1 --format=%s)" "drv: e again"

# a squash into an older commit keeps the target's id only
echo g >g
git add g
carve commit -m "drv: g" >/dev/null || fail "commit g"
carve squash-into --squash HEAD~2 HEAD >/dev/null || fail "squash into"
same "squash into" "$b" HEAD~1
assert_eq "$(git log -1 --format=%B HEAD~1 | grep -c '^Change-Id:')" 1

# a second id in a block: the problem, and tidying keeps the first
git commit -q --amend -m "drv: two

Change-Id: I0123456789abcdef0123456789abcdef01234567
Change-Id: Ifedcba9876543210fedcba9876543210fedcba98"
carve trailer-tidy HEAD >/dev/null || fail "tidy two"
assert_eq "$(ids)" "Change-Id: I0123456789abcdef0123456789abcdef01234567"
exit 0
