#!/bin/sh
# SPDX-License-Identifier: MIT
# git gone while git-carve-serve runs, as a disk that is unmounted: a
# request that needs git answers that git cannot be run, serve stays up,
# and once git is back the same request works.
. "$(dirname "$0")/../lib.sh"
new_repo
SERVE=$TESTS_DIR/../git-carve-serve

printf 'a\nb\n' >f.c
commit_all base
printf 'a x\nb\n' >f.c

path_without_git "$tmp/nogit"
mkdir -p "$tmp/gitdir"
ln -s "$(command -v git)" "$tmp/gitdir/git"
mkfifo "$tmp/in"
# there before serve opens it, so that request counts its lines
: >"$tmp/out"
PATH=$tmp/gitdir:$tmp/nogit "$SERVE" <"$tmp/in" >"$tmp/out" 2>"$tmp/err" &
pid=$!
exec 3>"$tmp/in"

# request <request>: send it and wait for its answer, the next line
asked=0
request() {
	asked=$((asked + 1))
	printf '%s\n' "$1" >&3
	_n=300
	while [ "$(wc -l <"$tmp/out")" -lt $asked ]; do
		kill -0 $pid 2>/dev/null || fail "serve exited: $(cat "$tmp/err")"
		_n=$((_n - 1))
		[ $_n -gt 0 ] || fail "no answer to $1"
		sleep 0.1
	done
}

request '{"op":"hello"}'
rm "$tmp/gitdir/git"
request '{"op":"stage","paths":["f.c"],"sels":["n1"]}'
answer 2 | grep -q 'cannot run git: there is no git in PATH' ||
	fail "the answer does not say git is gone: $(answer 2)"
[ -z "$(git diff --cached --name-only)" ] || fail "staged without git"
request '{"op":"status"}'
answer 3 | grep -q 'cannot run git' ||
	fail "status does not say git is gone: $(answer 3)"
ln -s "$(command -v git)" "$tmp/gitdir/git"
request '{"op":"stage","paths":["f.c"],"sels":["n1"]}'
answer 4 | grep -q '"err"' && fail "failed with git back: $(answer 4)"
exec 3>&-
wait $pid || fail "serve failed: $(cat "$tmp/err")"
assert_eq "$(git diff --cached --name-only)" f.c
