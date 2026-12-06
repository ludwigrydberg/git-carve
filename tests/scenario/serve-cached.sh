#!/bin/sh
# SPDX-License-Identifier: MIT
# A cached fixup-to into an older commit moves exactly the index whose id
# it checked: another git that stages more while the change is put onto
# the target, and
# puts the index back before the hand-off, gets nothing of that into the
# rewritten commits (the fixup is refused, or moves only what was
# checked).
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo
GIT_EDITOR=false EDITOR=false
export GIT_EDITOR EDITOR

printf '1\n2\n3\n' >a
printf 'b0\n' >b
printf 'x0\n' >x
commit_all "drv: base"
git branch -q -f up
git branch -q --set-upstream-to=up
printf '1\n2\n3\nt\n' >a
commit_all "drv: T"
target=$(git rev-parse HEAD)
printf 'b1\n' >b
printf 'x1\n' >x
commit_all "drv: L"
later=$(git rev-parse HEAD)
printf 'b0\n' >b
commit_all "drv: R"
tip_before=$(git rev-parse HEAD)

printf 'A\n2\n3\nt\n' >a
git add a
serve_one '{"op":"diff","all":true,"cached":true}'
id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")

pause_at "fixup:onto+fixup:handoff"
printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}\n' "$target" "$id" |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
# while the change is put onto the target: b of L staged too
cp .git/index "$tmp/index"
git update-index --cacheinfo "100644,$(git rev-parse "$later:b"),b"
pause_release
pause_reached $pid
# before the hand-off: the index as it was
cp "$tmp/index" .git/index
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
# refused, since the index moved, or done with exactly a: never b of L
if grep -qF '"ok":true' "$tmp/out"; then
	[ "$(git show HEAD~2:b)" = b0 ] || fail "b of L got into T: $(git show HEAD~2:b)"
	[ "$(git show HEAD~2:a | head -n 1)" = A ] || fail "a not in T"
	[ "$(git show HEAD~1:b)" = b1 ] || fail "L changed: $(git show HEAD~1:b)"
else
	grep -qF 'changed by another git meanwhile' "$tmp/out" ||
		fail "cached fixup: $(cat "$tmp/out")"
	[ "$(git rev-parse HEAD)" = "$tip_before" ] || fail "HEAD moved on refusal"
	[ "$(staged_names)" = "a " ] || fail "staged: $(staged_names)"
fi

# another git stages b at the hand-off: refused, no undo entry, b stays
git reset -q --hard "$(git rev-parse HEAD)"
git reset -q
printf 'A2\n2\n3\nt\n' >a
git add a
serve_one '{"op":"diff","all":true,"cached":true}'
id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")
target=$(git rev-parse HEAD~2)
head=$(git rev-parse HEAD)
n=$(carve undo --list | wc -l)
pause_at fixup:handoff
printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}\n' "$target" "$id" |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'b9\n' >b
git add b
staged_b=$(git rev-parse :b)
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "HEAD moved"
[ "$(carve undo --list | wc -l)" -eq "$n" ] || fail "the refusal has an undo entry"
[ "$(git rev-parse :b)" = "$staged_b" ] || fail "b not staged as the other git left it"
git reset -q b
git checkout -q -- b

# no private copy of the bound index, and another git stages b while
# the fixup checks: refused, nothing read from the live index, no undo
# entry, b staged as that git left it
pause_at fixup:checking
echo "{\"op\":\"fixup-to\",\"commit\":\"$target\",\"cached\":true,\"expect\":\"$id\"}" |
	GIT_CARVE_TEST_FLAGS=bound-copy-fails GIT_CARVE_PAUSE="$PAUSE" "$SERVE" \
	>"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'b10\n' >b
git add b
staged_b=$(git rev-parse :b)
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF 'cannot copy the index' "$tmp/out" || fail "without the copy: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "HEAD moved without the copy"
[ "$(carve undo --list | wc -l)" -eq "$n" ] || fail "an undo entry without the copy"
[ "$(git rev-parse :b)" = "$staged_b" ] || fail "b not staged as left"
git reset -q b
git checkout -q -- b

# a cached fixup into the older commit that goes through, and another git
# stages b before its undo entry: undo refuses, b stays staged
pause_at undo:record
printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}\n' "$target" "$id" |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'b11\n' >b
git add b
staged_b=$(git rev-parse :b)
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":true' "$tmp/out" || fail "cached fixup: $(cat "$tmp/out")"
must_fail carve undo
[ "$(git rev-parse :b)" = "$staged_b" ] || fail "undo unstaged b"

# a hook stages b as the fixup cleans up after the rewrite: the undo entry
# holds HEAD's tree, so undo refuses, and b stays staged. The rebase saves
# your files in refs/worktree/carve/worktree, where the hook acts.
git reset -q
git checkout -q -- a b
printf 'A3\n2\n3\nt\n' >a
git add a
serve_one '{"op":"diff","all":true,"cached":true}'
id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")
target=$(git rev-parse HEAD~2)
# (the hook also makes HEAD unreadable for a moment, until undo:after)
cat >.git/hooks/reference-transaction <<EOF2
#!/bin/sh
[ "\$1" = committed ] || exit 0
while read -r old new ref; do
	case \$ref in
	refs/worktree/carve/worktree)
		case \$new in *[!0]*) ;; *)
			printf 'b hook\\n' >b && git add b && : >"$tmp/hook-ran"
			chmod a-r .git/HEAD ;;
		esac ;;
	esac
done
EOF2
chmod +x .git/hooks/reference-transaction
rm -f "$tmp/hook-ran"
pause_at undo:after
printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}\n' "$target" "$id" |
	GIT_CARVE_TEST_FLAGS=no-fast-move GIT_CARVE_PAUSE="$PAUSE" "$SERVE" \
	>"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
chmod u+r .git/HEAD
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
rm .git/hooks/reference-transaction
grep -qF '"ok":true' "$tmp/out" || fail "fixup with the hook: $(cat "$tmp/out")"
if [ -e "$tmp/hook-ran" ]; then
	[ "$(git show :b)" = "b hook" ] || fail "the hook's b is not staged"
	staged_b=$(git rev-parse :b)
	carve undo >/dev/null 2>&1
	[ "$(git rev-parse :b)" = "$staged_b" ] || fail "undo unstaged the hook's b"
elif git version | awk '{ split($3, v, "."); exit !(v[1] > 2 || (v[1] == 2 && v[2] >= 28)) }'; then
	fail "the reference-transaction hook did not run"
else
	echo "SKIP: no reference-transaction hook before git 2.28"
fi

# without a rebase the branch moves last, and a hook stages b then: undo
# refuses as well, and b stays staged
if have_git_replay; then
	git reset -q
	git checkout -q -- a b
	printf 'A5\n2\n3\nt\n' >a
	git add a
	serve_one '{"op":"diff","all":true,"cached":true}'
	id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")
	target=$(git rev-parse HEAD~2)
	cat >.git/hooks/reference-transaction <<EOF2
#!/bin/sh
[ "\$1" = committed ] || exit 0
while read -r old new ref; do
	case \$ref in
	refs/heads/*)
		printf 'b hook2\\n' >b && git add b && : >"$tmp/hook-ran" ;;
	esac
done
EOF2
	chmod +x .git/hooks/reference-transaction
	rm -f "$tmp/hook-ran"
	serve_one "$(printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}' "$target" "$id")"
	rm .git/hooks/reference-transaction
	grep -qF '"ok":true' "$tmp/out" || fail "fast fixup with the hook: $(cat "$tmp/out")"
	[ -e "$tmp/hook-ran" ] || fail "fast: the hook did not run"
	[ "$(git show :b)" = "b hook2" ] || fail "fast: the hook's b is not staged"
	staged_b=$(git rev-parse :b)
	carve undo >/dev/null 2>&1
	[ "$(git rev-parse :b)" = "$staged_b" ] || fail "fast: undo unstaged the hook's b"
fi
git reset -q
git checkout -q -- b

# the first copy of the index cannot be made, and another git staged b:
# refused, no undo entry, b as that git left it
printf 'A4\n2\n3\nt\n' >a
git add a
serve_one '{"op":"diff","all":true,"cached":true}'
id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")
target=$(git rev-parse HEAD~2)
head=$(git rev-parse HEAD)
n=$(carve undo --list | wc -l)
pause_at undo:begun
printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}\n' "$target" "$id" |
	GIT_CARVE_TEST_FLAGS=index-copy-fails GIT_CARVE_PAUSE="$PAUSE" "$SERVE" \
	>"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'b12\n' >b
git add b
staged_b=$(git rev-parse :b)
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "HEAD moved"
[ "$(carve undo --list | wc -l)" -eq "$n" ] || fail "the refusal has an undo entry"
[ "$(git rev-parse :b)" = "$staged_b" ] || fail "b not staged as left"

# From here on the rebase, which saves your files while it runs. Without
# it (git replay) nothing is saved, and none of this can happen.
GIT_CARVE_TEST_FLAGS=no-fast-move
export GIT_CARVE_TEST_FLAGS

# b saved by another program (and in the second run staged too) as the
# rebase ends, before git carve puts the files back: both stay, and the
# files from before stay saved in the ref the warning names
for stage in no yes; do
	git reset -q
	git checkout -q -- a b
	printf 'local\n' >x
	printf 'A%s\n2\n3\nt\n' "$stage" >a
	git add a
	serve_one '{"op":"diff","all":true,"cached":true}'
	id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")
	target=$(git rev-parse HEAD~2)
	pause_at fixup:restore
	printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}\n' "$target" "$id" |
		GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
	pid=$!
	pause_reached $pid
	printf 'saved %s\n' "$stage" >b
	[ $stage = yes ] && git add b
	staged_b=$(git rev-parse :b)
	pause_release
	wait $pid || fail "server: $(cat "$tmp/err")"
	grep -qF '"ok":true' "$tmp/out" || fail "fixup: $(cat "$tmp/out")"
	grep -qF 'stay saved in refs/worktree/carve/worktree' "$tmp/out" ||
		fail "no word of the saved files: $(cat "$tmp/out")"
	[ "$(cat b)" = "saved $stage" ] || fail "the save of b lost ($stage): $(cat b)"
	[ "$(git rev-parse :b)" = "$staged_b" ] || fail "the stage of b lost ($stage)"
	[ "$(git show HEAD~2:a | head -n 1)" = "A$stage" ] || fail "a not in T ($stage)"
	git rev-parse -q --verify refs/worktree/carve/worktree >/dev/null ||
		fail "the saved files are gone ($stage)"
	git stash apply -q refs/worktree/carve/worktree 2>/dev/null
	[ "$(cat x)" = local ] || fail "x not back from the saved files ($stage)"
	git update-ref -d refs/worktree/carve/worktree
done

# files left saved by a fixup (as above, b saved while it ran), then:
git reset -q
git checkout -q -- a b x
printf 'local\n' >x
printf 'Ap\n2\n3\nt\n' >a
git add a
serve_one '{"op":"diff","all":true,"cached":true}'
id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")
pause_at fixup:restore
printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}\n' \
	"$(git rev-parse HEAD~2)" "$id" |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'saved p\n' >b
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF 'stay saved in refs/worktree/carve/worktree' "$tmp/out" ||
	fail "not left saved: $(cat "$tmp/out")"
pending=$(git rev-parse refs/worktree/carve/worktree)
[ "$(git show "$pending:x")" = local ] || fail "x not in the saved files"

# a second fixup that has files to save is refused, nothing changed
printf 'Aq\n2\n3\nt\n' >a
git add a
serve_one '{"op":"diff","all":true,"cached":true}'
id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")
head=$(git rev-parse HEAD)
index=$(git ls-files -s | git hash-object --stdin)
n=$(carve undo --list | wc -l)
serve_one "$(printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}' "$(git rev-parse HEAD~2)" "$id")"
grep -qF 'still saved in refs/worktree/carve/worktree' "$tmp/out" ||
	fail "second fixup: $(cat "$tmp/out")"
[ "$(git rev-parse refs/worktree/carve/worktree)" = "$pending" ] ||
	fail "the saved files were replaced"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "HEAD moved on the refusal"
[ "$(git ls-files -s | git hash-object --stdin)" = "$index" ] || fail "the index changed"
[ "$(cat b)" = "saved p" ] || fail "b changed on the refusal"
[ "$(carve undo --list | wc -l)" -eq "$n" ] || fail "the refusal has an undo entry"

# staging and committing go on, and so does a squash with nothing to
# save (the clean branch of save_worktree): the saved files stay
git reset -q
git checkout -q -- .
printf 'c2\n' >c
serve_one '{"op":"stage-file","paths":["c"]}'
grep -qF '"ok":true' "$tmp/out" || fail "stage-file: $(cat "$tmp/out")"
serve_one '{"op":"commit","message":"drv: c2"}'
grep -qF '"ok":true' "$tmp/out" || fail "commit: $(cat "$tmp/out")"
printf 'c3\n' >c
git add c
git commit -q --fixup HEAD
serve_one '{"op":"squash"}'
grep -qF '"ok":true' "$tmp/out" || fail "squash: $(cat "$tmp/out")"
[ "$(git rev-parse refs/worktree/carve/worktree)" = "$pending" ] ||
	fail "an operation with nothing to save took the saved files"

# gc keeps them and says so
carve gc --force >"$tmp/gc" 2>&1 || fail "gc: $(cat "$tmp/gc")"
grep -qF "kept refs/worktree/carve/worktree" "$tmp/gc" || fail "gc: $(cat "$tmp/gc")"
[ "$(git rev-parse refs/worktree/carve/worktree)" = "$pending" ] || fail "gc dropped them"

# put back and dropped: the next fixup saves and puts back its own
git stash apply -q refs/worktree/carve/worktree
[ "$(cat x)" = local ] || fail "x not back"
git update-ref -d refs/worktree/carve/worktree
printf 'As\n2\n3\nt\n' >a
git add a
serve_one '{"op":"diff","all":true,"cached":true}'
id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")
serve_one "$(printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}' "$(git rev-parse HEAD~2)" "$id")"
grep -qF '"ok":true' "$tmp/out" || fail "fixup after: $(cat "$tmp/out")"
[ "$(cat x)" = local ] || fail "x not put back by the fixup"
! git rev-parse -q --verify refs/worktree/carve/worktree >/dev/null ||
	fail "the fixup's own snapshot was not released"

# another git stages b after the check and before the index is put back:
# its blob stays staged, and the files from before stay saved
git reset -q
git checkout -q -- .
printf 'local again\n' >x
printf 'At\n2\n3\nt\n' >a
git add a
serve_one '{"op":"diff","all":true,"cached":true}'
id=$(sed 's/.*"all_id":"\([0-9a-f]*\)".*/\1/' "$tmp/out")
pause_at restore:publish
printf '{"op":"fixup-to","commit":"%s","cached":true,"expect":"%s"}\n' \
	"$(git rev-parse HEAD~2)" "$id" |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'b late\n' >b
git add b
staged_b=$(git rev-parse :b)
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":true' "$tmp/out" || fail "fixup: $(cat "$tmp/out")"
grep -qF 'stay saved in refs/worktree/carve/worktree' "$tmp/out" ||
	fail "no word of the saved files: $(cat "$tmp/out")"
[ "$(git rev-parse :b)" = "$staged_b" ] || fail "the late stage of b was lost"
git rev-parse -q --verify refs/worktree/carve/worktree >/dev/null ||
	fail "the saved files are gone"
exit 0
