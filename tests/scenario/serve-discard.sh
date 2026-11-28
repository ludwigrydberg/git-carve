#!/bin/sh
# SPDX-License-Identifier: MIT
# Throwing lines away writes a file only while it is what was checked: a
# save of another program meanwhile is refused and kept, and the files
# already written go back. A refused batch keeps the intent-to-add entry
# of a new file, and undo of a discarded new file brings both back. A
# save while a later file is checked is refused and kept. A split target
# that cannot be written puts the file back. A symlink is a file too: a
# changed target and a regular file in its place are thrown away and
# undone, and a refused batch keeps the regular file's bytes. A file
# written between its save and its write is refused, even when it is
# written back to the same bytes.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo
GIT_EDITOR=false EDITOR=false
export GIT_EDITOR EDITOR

printf '1\n' >f
printf '1\n' >g
commit_all "drv: base"
printf '1\nF\n' >f
printf '1\nG\n' >g
idf=$(id_of f) idg=$(id_of g)
n0=$(carve undo --list | wc -l)

# g saved by another program while f is thrown away: refused, g kept
pause_at discard:write
printf '{"op":"discard","paths":["f","g"],"sels":["n2","n2"],"expects":["%s","%s"]}\n' \
	"$idf" "$idg" | GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
pause_release
pause_reached $pid
printf '1\nG\nnew\n' >g
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF 'g was changed meanwhile' "$tmp/out" || fail "discard: $(cat "$tmp/out")"
[ "$(cat f)" = "$(printf '1\nF')" ] || fail "f not put back: $(cat f)"
[ "$(cat g)" = "$(printf '1\nG\nnew')" ] || fail "the save of g lost: $(cat g)"
[ "$(carve undo --list | wc -l)" -eq "$n0" ] || fail "an undo entry"

# a refused batch keeps the intent-to-add entry of a new file
printf 'n\n' >new
git add -N new
ita=$(git ls-files --debug new | git hash-object --stdin)
serve_one '{"op":"discard","paths":["new","f"],"sels":["","n99"]}'
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(cat new)" = n ] || fail "new not put back"
[ "$(git ls-files --debug new | git hash-object --stdin)" = "$ita" ] ||
	fail "intent-to-add lost: $(git ls-files --debug new)"

# a discarded new file and its undo: the file and its entry back
serve_one '{"op":"discard-file","paths":["new"]}'
grep -qF '"ok":true' "$tmp/out" || fail "discard-file: $(cat "$tmp/out")"
[ ! -e new ] || fail "new still there"
carve undo >/dev/null || fail "undo"
[ "$(cat new)" = n ] || fail "undo: new not back"
[ -n "$(git ls-files new)" ] || fail "undo: new no longer in the index"

# a saved while g is checked: what was checked is what is written
git reset -q
rm -f new
printf '1\nF\n' >f
printf '1\nG\n' >g
idf=$(id_of f) idg=$(id_of g)
pause_at discard:check
printf '{"op":"discard","paths":["f","g"],"sels":["",""],"expects":["%s","%s"]}\n' \
	"$idf" "$idg" | GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
pause_release
pause_reached $pid
printf '1\nF\nsaved\n' >f
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "discard went through: $(cat "$tmp/out")"
[ "$(cat f)" = "$(printf '1\nF\nsaved')" ] || fail "the save of f lost: $(cat f)"
[ "$(cat g)" = "$(printf '1\nG')" ] || fail "g changed: $(cat g)"

# a split whose target cannot be written: the file goes back
printf '1\n' >f
printf '1\n' >g
git add f g
git commit -q -m "drv: back to one"
printf '1\nF\n' >f
git add f
git commit -q -m "drv: f"
serve_one '{"op":"split"}'
grep -qF '"ok":true' "$tmp/out" || fail "split: $(cat "$tmp/out")"
target=$(cat .git/carve/target)
n=$(carve undo --list | wc -l)
: >.git/carve/target-index.lock
serve_one '{"op":"discard-file","paths":["f"]}'
rm .git/carve/target-index.lock
grep -qF '"ok":false' "$tmp/out" || fail "discard went through: $(cat "$tmp/out")"
[ "$(cat f)" = "$(printf '1\nF')" ] || fail "f not put back: $(cat f)"
[ "$(cat .git/carve/target)" = "$target" ] || fail "target changed"
[ "$(carve undo --list | wc -l)" -eq "$n" ] || fail "an undo entry"
serve_one '{"op":"split-abort"}'

# a tracked symlink
git reset -q --hard
ln -s t1 ln
git add ln
git commit -q -m "drv: ln"
rm ln
ln -s t2 ln
serve_one '{"op":"discard-file","paths":["ln"]}'
grep -qF '"ok":true' "$tmp/out" || fail "discard of the target: $(cat "$tmp/out")"
[ "$(readlink ln)" = t1 ] || fail "target not thrown away: $(readlink ln)"
carve undo >/dev/null || fail "undo of the target"
[ "$(readlink ln)" = t2 ] || fail "undo of the target: $(readlink ln)"
rm ln
printf 'mine\n' >./ln
printf '1\nF\n' >f
serve_one '{"op":"discard","paths":["ln","f"],"sels":["","n99"]}'
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ ! -L ln ] && [ "$(cat ln)" = mine ] || fail "the file in place of ln lost"
serve_one '{"op":"discard-file","paths":["ln"]}'
grep -qF '"ok":true' "$tmp/out" || fail "discard of the file: $(cat "$tmp/out")"
[ "$(readlink ln)" = t1 ] || fail "ln not a symlink again"
carve undo >/dev/null || fail "undo of the file"
[ ! -L ln ] && [ "$(cat ln)" = mine ] || fail "undo of the file in place of ln"

# f is A, the id is of B: B while it is checked, A again before the write
git reset -q --hard
printf '1\nB\n' >f
idb=$(id_of f)
printf '1\nA\n' >f
pause_at "discard:check+discard:write"
printf '{"op":"discard","paths":["f"],"sels":["n2"],"expects":["%s"]}\n' "$idb" |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf '1\nB\n' >f
pause_release
pause_reached $pid
printf '1\nA\n' >f
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "discard of A by the id of B: $(cat "$tmp/out")"
[ "$(cat f)" = "$(printf '1\nA')" ] || fail "A changed: $(cat f)"

# new marked intent-to-add after undo took its before state: undo of the
# discard brings back the flag the discard began from
git reset -q --hard
printf 'n\n' >new
pause_at undo:begun
echo '{"op":"discard-file","paths":["new"]}' |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
git add -N new
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":true' "$tmp/out" || fail "discard of new: $(cat "$tmp/out")"
carve undo >/dev/null || fail "undo of new"
[ "$(cat new)" = n ] || fail "undo: new not back"
[ -n "$(git ls-files new)" ] || fail "undo: new not intent-to-add again"
git rm -q --cached new
rm new

# a whole-file discard: f saved after git prepared the result, refused
git reset -q --hard
printf '1\nX\n' >f
printf '1\nG\n' >g
pause_at discard:put
echo '{"op":"discard-file","paths":["f"]}' |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'saved\n' >f
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF 'f was changed meanwhile' "$tmp/out" || fail "discard: $(cat "$tmp/out")"
[ "$(cat f)" = saved ] || fail "the save of f lost: $(cat f)"

# f saved once it was put in place, and g fails: the save stays
printf '1\nX\n' >f
pause_at discard:write
printf '{"op":"discard","paths":["f","g"],"sels":["","n99"]}\n' |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
pause_release
pause_reached $pid
git diff --quiet -- f || fail "f not thrown away yet: $(cat f)"
printf 'saved\n' >f
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(cat f)" = saved ] || fail "the rollback took the save: $(cat f)"

# a symlink this system cannot make, a regular file in its place: kept
git reset -q --hard
long=$(awk 'BEGIN { for (i = 0; i < 5000; i++) printf "x" }')
blob=$(printf '%s' "$long" | git hash-object -w --stdin)
git update-index --add --cacheinfo "120000,$blob,toolong"
git commit -q -m "drv: a long symlink"
printf 'mine\n' >toolong
n=$(carve undo --list | wc -l)
serve_one '{"op":"discard-file","paths":["toolong"]}'
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ ! -L toolong ] && [ "$(cat toolong)" = mine ] || fail "the file in place of toolong lost"
[ "$(carve undo --list | wc -l)" -eq "$n" ] || fail "an undo entry"
# the same where the state directory is on another file system: refused
# before anything is touched
# (straight to the server: an assignment before a function stays in sh)
echo '{"op":"discard-file","paths":["toolong"]}' |
	GIT_CARVE_TEST_FLAGS=other-fs "$SERVE" >"$tmp/out" 2>"$tmp/err"
grep -qF 'only with the git directory on the work tree' "$tmp/out" ||
	fail "in place: $(cat "$tmp/out")"
[ ! -L toolong ] && [ "$(cat toolong)" = mine ] || fail "the file in place lost"
[ "$(carve undo --list | wc -l)" -eq "$n" ] || fail "an undo entry in place"
rm toolong
git rm -q --cached toolong
git commit -q -m "drv: no long symlink"

# the permissions git checkout gives, with the umask
umask 022
printf 'p\n' >plain
printf 'x\n' >exe
chmod 755 exe
git add plain exe
git commit -q -m "drv: plain and exe"
printf 'P\n' >plain
printf 'X\n' >exe
serve_one '{"op":"discard-file","paths":["plain","exe"]}'
grep -qF '"ok":true' "$tmp/out" || fail "discard: $(cat "$tmp/out")"
[ -n "$(find plain -perm 0644)" ] || fail "plain: not 0644"
[ -n "$(find exe -perm 0755)" ] || fail "exe: not 0755"

# a file whose directory is gone: both back, undo takes the file again
mkdir d
printf 'df\n' >d/f
git add d/f
git commit -q -m "drv: d/f"
rm -r d
serve_one '{"op":"discard-file","paths":["d/f"]}'
grep -qF '"ok":true' "$tmp/out" || fail "discard of d/f: $(cat "$tmp/out")"
[ "$(cat d/f)" = df ] || fail "d/f not back"
carve undo >/dev/null || fail "undo of d/f"
[ ! -e d/f ] || fail "undo left d/f"

# core.symlinks=false: the link is a file with its target, and stays one
ln -s t1 sl
git add sl
git commit -q -m "drv: sl"
rm sl
printf 't1' >sl
git update-index --refresh -q >/dev/null 2>&1
git config core.symlinks false
printf 'changed' >sl
serve_one '{"op":"discard-file","paths":["sl"]}'
grep -qF '"ok":true' "$tmp/out" || fail "discard of sl: $(cat "$tmp/out")"
[ ! -L sl ] && [ "$(cat sl)" = t1 ] || fail "sl: $(ls -l sl)"
carve undo >/dev/null || fail "undo of sl"
[ ! -L sl ] && [ "$(cat sl)" = changed ] || fail "undo of sl: $(ls -l sl)"
git config --unset core.symlinks

# git add -A while the checkout is prepared: nothing of it gets staged
printf '1\nY\n' >f
pause_at discard:put
echo '{"op":"discard-file","paths":["f"]}' |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
git add -A
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
! git ls-files | grep -q carve || fail "staged: $(git ls-files | grep carve)"
git reset -q

# f saved while a discard of a line it does not have is at work: kept
git reset -q --hard
printf '1\nZ\n' >f
pause_at discard:apply
echo '{"op":"discard","paths":["f"],"sels":["n99"]}' |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
printf 'saved now\n' >f
pause_release
wait $pid || fail "server: $(cat "$tmp/err")"
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(cat f)" = "saved now" ] || fail "the save of f lost: $(cat f)"

# on another file system with a post-checkout hook: refused before git
# checkout, so neither f nor the hook is touched
printf '1\nZ\n' >f
printf '#!/bin/sh\nprintf "hook save\\n" >f\nexit 1\n' >.git/hooks/post-checkout
chmod +x .git/hooks/post-checkout
echo '{"op":"discard-file","paths":["f"]}' |
	GIT_CARVE_TEST_FLAGS=other-fs "$SERVE" >"$tmp/out" 2>"$tmp/err"
rm .git/hooks/post-checkout
grep -qF '"ok":false' "$tmp/out" || fail "went through with the hook: $(cat "$tmp/out")"
[ "$(cat f)" = "$(printf '1\nZ')" ] || fail "f changed: $(cat f)"
git checkout -q -- f
exit 0
