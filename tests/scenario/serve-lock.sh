#!/bin/sh
# SPDX-License-Identifier: MIT
# One operation of git carve at a time across processes: a second
# git-carve-serve and gc --force are refused while a batch is stopped
# before it publishes, nothing of the index outside the batch changes, and
# two servers that take turns keep both their undo entries.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo
GIT_EDITOR=false EDITOR=false
export GIT_EDITOR EDITOR

for f in a b c keep1 keep2; do printf '1\n' >$f; done
commit_all "drv: base"
for f in a b c; do printf '1\n2\n' >$f; done
start=$(git write-tree)
entries=$(git ls-files -s | git hash-object --stdin)

# serve_one <request>: its answer in $tmp/out
serve_one() {
	printf '%s\n' "$1" | "$SERVE" >"$tmp/out" 2>"$tmp/err" ||
		fail "git-carve-serve: $(cat "$tmp/err")"
}
stage_req() {
	printf '{"op":"stage","paths":[%s],"sels":[%s]}' "$1" "$2"
}

# a batch stopped before it publishes holds the lock
pause_at batch:publish
stage_req '"a","b"' '"",""' | GIT_CARVE_PAUSE="$PAUSE" "$SERVE" \
	>"$tmp/a.out" 2>"$tmp/a.err" &
pid=$!
pause_reached $pid
serve_one "$(stage_req '"c"' '""')"
grep -qF 'another git carve is at stage' "$tmp/out" ||
	fail "second server not refused: $(cat "$tmp/out")"
carve gc --force >"$tmp/gc" 2>&1 && fail "gc ran under the batch"
grep -qF 'another git carve is at stage' "$tmp/gc" || fail "gc: $(cat "$tmp/gc")"
[ "$(git write-tree)" = "$start" ] || fail "index changed while stopped"
pause_release
wait $pid || fail "batch: $(cat "$tmp/a.err")"
grep -qF '"ok":true' "$tmp/a.out" || fail "batch: $(cat "$tmp/a.out")"
[ "$(git diff --cached --name-only | tr '\n' ' ')" = "a b " ] ||
	fail "staged: $(git diff --cached --name-only)"
[ "$(git ls-files | tr '\n' ' ')" = "a b c keep1 keep2 " ] ||
	fail "entries: $(git ls-files)"
[ ! -e .git/carve/lock ] || fail "lock left behind"
carve undo >/dev/null || fail "undo of the batch"
[ "$(git write-tree)" = "$start" ] || fail "undo of the batch: index"
[ "$(git ls-files -s | git hash-object --stdin)" = "$entries" ] ||
	fail "undo of the batch: entries"

# two servers taking turns: a refused request of A, a stage of B, a stage
# of A, and both entries undo
mkfifo "$tmp/in" "$tmp/aout"
"$SERVE" <"$tmp/in" >"$tmp/aout" 2>"$tmp/aerr" &
apid=$!
exec 3>"$tmp/in" 4<"$tmp/aout"
ask() {
	echo "$1" >&3
	IFS= read -r reply <&4 || fail "server A: $(cat "$tmp/aerr")"
}
n0=$(carve undo --list | wc -l)
ask "$(stage_req '"a"' '"n99"')"
case $reply in *'"ok":false'*) ;; *) fail "n99 went through: $reply" ;; esac
serve_one "$(stage_req '"b"' '""')"
grep -qF '"ok":true' "$tmp/out" || fail "B: $(cat "$tmp/out")"
ask "$(stage_req '"a"' '""')"
case $reply in *'"ok":true'*) ;; *) fail "A: $reply" ;; esac
exec 3>&- 4<&-
wait $apid
[ "$(carve undo --list | wc -l)" -eq $((n0 + 2)) ] ||
	fail "entries: $(carve undo --list)"
carve undo >/dev/null || fail "first undo"
carve undo >/dev/null || fail "second undo"
[ "$(git write-tree)" = "$start" ] || fail "after two undos: $(git status --short)"
exit 0
