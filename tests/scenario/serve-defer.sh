#!/bin/sh
# SPDX-License-Identifier: MIT
# git-carve-serve keeps the undo undo_count of stages and unstages back and
# writes them once the requests pause, as the TUI does. Each is still one
# entry. An undo request, another change and the end of the input write
# them first.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo

printf '1\n2\n3\n' >a
commit_all "drv: base"
printf 'A\n2\nC\n' >a
line_req() { printf '{"op":"stage","paths":["a"],"sels":["%s"]}' "$1"; }

mkfifo "$tmp/in" "$tmp/out"
"$SERVE" <"$tmp/in" >"$tmp/out" 2>"$tmp/err" &
pid=$!
exec 3>"$tmp/in" 4<"$tmp/out"
req() {
	echo "$1" >&3
	IFS= read -r reply <&4 || fail "server: $(cat "$tmp/err")"
	case $reply in *'"ok":true'*) ;; *) fail "$1: $reply" ;; esac
}

# two stages, written in the pause after them while the input stays open
req "$(line_req o1,n1)"
req "$(line_req o3,n3)"
i=0
while [ "$(undo_count)" != 2 ]; do
	i=$((i + 1))
	[ $i -le 300 ] || fail "not written in a pause: $(undo_count) undo_count"
	sleep 0.1
done

# an undo request writes the unstage kept back first, and undoes it,
# which takes its entry away
req '{"op":"unstage","paths":["a"],"sels":["o3,n3"]}'
req '{"op":"undo"}'
assert_index_text a 'A\n2\nC\n'

# the end of the input writes what is kept back
req '{"op":"unstage","paths":["a"],"sels":["o1,n1"]}'
exec 3>&- 4<&-
wait $pid || fail "server: $(cat "$tmp/err")"
[ "$(undo_count)" = 3 ] || fail "undo_count: $(carve undo --list)"
assert_index_text a '1\n2\nC\n'
carve undo >/dev/null || fail "undo of the unstage"
carve undo >/dev/null || fail "undo of the second stage"
carve undo >/dev/null || fail "undo of the first stage"
[ "$(git write-tree)" = "$(git rev-parse HEAD^{tree})" ] ||
	fail "after the undos: $(git diff --cached)"
exit 0
