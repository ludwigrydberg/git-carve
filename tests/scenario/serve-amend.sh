#!/bin/sh
# SPDX-License-Identifier: MIT
# fixup-to into HEAD is git's own amend, guarded: a "parent" line of the
# message stays text, notes and the encoding of the message are kept, a
# pending merge refuses it, another git's commit at the amend is never
# rewound or amended and its index is left alone, the undo entry holds the
# index the amend made, a cached fixup moves exactly the index it
# checked, and the amend is signed as configured.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo
GIT_EDITOR=false EDITOR=false
export GIT_EDITOR EDITOR

fixup_head() {
	printf '{"op":"fixup-to","commit":"%s","paths":["a"],"sels":["o1,n1"]}\n' \
		"$(git rev-parse HEAD)"
}
parents() { git cat-file commit "$1" | sed -n '/^$/q;s/^parent //p' | tr '\n' ' '; }

# a root commit whose message has a line "parent <oid>"
printf '1\n2\n' >a
printf '1\n' >b
git add a b
other=$(git commit-tree "$(git write-tree)" -m other </dev/null)
printf 'drv: root\n\nparent %s\n' "$other" | git commit -q -F -
printf 'A\n2\n' >a
serve_one "$(fixup_head)"
grep -qF '"ok":true' "$tmp/out" || fail "fixup into the root: $(cat "$tmp/out")"
[ -z "$(parents HEAD)" ] || fail "the root has parents: $(parents HEAD)"
[ "$(git show HEAD:a | head -n 1)" = A ] || fail "not amended"

# notes rewritten as git commit --amend does, the encoding kept
git notes add -m "a note" HEAD
git config notes.rewriteRef refs/notes/commits
printf 'a\n' >c
git add c
printf '\223\372\226{\214\352\n' >"$tmp/msg"
git -c i18n.commitEncoding=SHIFT-JIS commit -q -F "$tmp/msg"
git notes add -m "the c note" HEAD
printf 'AA\n2\n' >a
serve_one "$(fixup_head)"
grep -qF '"ok":true' "$tmp/out" || fail "fixup: $(cat "$tmp/out")"
[ "$(git notes show HEAD)" = "the c note" ] || fail "the note lost"
[ "$(git log -1 --format=%B HEAD)" = "日本語" ] ||
	fail "the message: $(git log -1 --format=%B HEAD)"

# a merge in progress refuses it
git checkout -q -b side HEAD~1
printf 'side\n' >s
git add s
git commit -q -m "drv: side"
git checkout -q -
git merge -q --no-ff --no-commit side >/dev/null 2>&1
head=$(git rev-parse HEAD)
serve_one '{"op":"diff","all":true,"cached":true}'
id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")
serve_one "$(printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}' "$head" "$id")"
grep -qF 'merge, cherry-pick or revert is in progress' "$tmp/out" ||
	fail "during a merge: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "HEAD moved during the merge"
[ -f .git/MERGE_HEAD ] || fail "the merge is gone"
git merge --abort

# another git commits b and the lines at the amend: refused, that commit
# stays, and its clean index too
pause_at fixup:amend
printf 'AC\n2\n' >a
fixup_head | GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'b2\n' >b
git add a b
git commit -q -m "drv: outside"
outside=$(git rev-parse HEAD)
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$outside" ] || fail "HEAD not at the outside commit"
git diff --cached --quiet || fail "a reversal staged: $(git diff --cached --stat)"

# another git stages b before the undo entry: undo refuses, b stays
printf 'AD\n2\n' >a
pause_at undo:record
fixup_head | GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'b3\n' >b
git add b
staged_b=$(git rev-parse :b)
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":true' "$tmp/out" || fail "fixup: $(cat "$tmp/out")"
must_fail carve undo
[ "$(git rev-parse :b)" = "$staged_b" ] || fail "undo unstaged b"
git reset -q

# a cached fixup: b staged by another git after the check is not moved
printf 'AE\n2\n' >a
git add a
serve_one '{"op":"diff","all":true,"cached":true}'
id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")
head=$(git rev-parse HEAD)
pause_at fixup:amend
printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}\n' "$head" "$id" |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'b4\n' >b
git add b
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "cached fixup went through: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "HEAD moved"
[ "$(git show HEAD:b)" != b4 ] || fail "b was moved into HEAD"
[ "$(staged_names)" = "a b " ] || fail "staged: $(staged_names)"

# a cached fixup into HEAD: b staged when undo looks, a again when the
# fixup checks: undo of it brings back a staged, as it was checked
git reset -q
git checkout -q -- a b
printf 'AH\n2\n' >a
git add a
serve_one '{"op":"diff","all":true,"cached":true}'
ida=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")
head=$(git rev-parse HEAD)
git reset -q
printf 'bh\n' >b
git add b
pause_at undo:begun
printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}\n' "$head" "$ida" |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
git reset -q
git add a
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":true' "$tmp/out" || fail "cached fixup: $(cat "$tmp/out")"
carve undo >/dev/null || fail "undo of the cached fixup"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "undo left HEAD"
[ "$(staged_names)" = "a " ] || fail "undo staged: $(staged_names)"
git reset -q
git checkout -q -- a b

# commit.gpgSign: the amend is signed as git commit --amend signs it
git reset -q
git checkout -q -- a b
if command -v ssh-keygen >/dev/null 2>&1 &&
	ssh-keygen -q -t ed25519 -N '' -f "$tmp/key" >/dev/null 2>&1; then
	git config gpg.format ssh
	git config user.signingkey "$tmp/key"
	git config commit.gpgSign true
	if git commit -q --allow-empty -m "drv: signed" 2>/dev/null; then
		printf 'AF\n2\n' >a
		serve_one "$(fixup_head)"
		grep -qF '"ok":true' "$tmp/out" ||
			fail "signed fixup: $(cat "$tmp/out")
a: $(od -c a | head -n 2)
index: $(git ls-files -s --debug a)
diff: $(git diff -- a)
status: $(git status --porcelain)"
		git cat-file commit HEAD | grep -q '^gpgsig ' ||
			fail "the amend is not signed"
	fi
	git config --unset commit.gpgSign
fi
exit 0
