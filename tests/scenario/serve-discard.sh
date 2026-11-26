#!/bin/sh
# SPDX-License-Identifier: MIT
# Throwing lines away writes a file only while it is what was checked: a
# save of another program meanwhile is refused and kept, and the files
# already written go back. A refused batch keeps the intent-to-add entry
# of a new file, and undo of a discarded new file brings both back.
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
exit 0
