#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin and files left saved to put back: a fixup during which
# another program saves a file answers with the warning that names the
# saved files, the user puts them back and drops the ref, and the next
# fixup from Vim saves and puts back its own files.
. "$(dirname "$0")/../lib.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
plugin=$(cd "$TESTS_DIR/../vim" && pwd)
new_repo
GIT_EDITOR=false EDITOR=false
export GIT_EDITOR EDITOR
# the rebase, which saves your files while it runs (git replay saves none)
GIT_CARVE_TEST_FLAGS=no-fast-move
export GIT_CARVE_TEST_FLAGS

printf '1\n2\n3\n' >a
printf 'b0\n' >b
printf 'x0\n' >x
commit_all "drv: base"
printf '1\n2\n3\nt\n' >a
commit_all "drv: T"
target=$(git rev-parse HEAD)
printf 'b1\n' >b
commit_all "drv: L"

# fixup <name>: from Vim, the staged change into T, its answer in
# $tmp/<name>
fixup() {
	cat >"$tmp/$1.vim" <<EOF2
vim9script
import autoload 'carve/server.vim'
g:carve_serve = '$SERVE'
g:carve_timeout = 60000
var top = server.Open('$PWD').top
var d = server.Request(top, {op: 'diff', all: true, cached: true})
# yes: the answer to the question before the rewrite
var a = server.Request(top, {op: 'fixup-to', commit: '$target', cached: true,
  expect: get(d, 'all_id', ''), yes: true})
writefile([string(get(a, 'ok', false)), get(a, 'warn', ''),
  get(a, 'err', '')], '$tmp/$1')
qa!
EOF2
	vim -Nu NONE -es --cmd "set rtp^=$plugin" -S "$tmp/$1.vim" ||
		fail "vim exited with $?: $(cat "$tmp/$1" 2>/dev/null)"
}

# the first fixup: x has a local edit, and b is saved as it ends
printf 'local\n' >x
printf 'A\n2\n3\nt\n' >a
git add a
pause_at fixup:restore
GIT_CARVE_PAUSE=$PAUSE
export GIT_CARVE_PAUSE
fixup first &
vim=$!
# the server is a child of Vim: the pause is reached when it waits
cat "$tmp/pause/at" >/dev/null
printf 'saved\n' >b
pause_release
wait $vim || fail "the first fixup from Vim"
unset GIT_CARVE_PAUSE
[ "$(sed -n 1p "$tmp/first")" = true ] || fail "first: $(cat "$tmp/first")"
grep -qF 'stay saved in refs/worktree/carve/worktree' "$tmp/first" ||
	fail "no warning in Vim: $(cat "$tmp/first")"
[ "$(cat b)" = saved ] || fail "the save of b lost"
[ "$(git show HEAD~1:a | head -n 1)" = A ] || fail "a not in T"

# the user puts the files back and drops the ref, as the warning says
git stash apply -q refs/worktree/carve/worktree
git update-ref -d refs/worktree/carve/worktree
[ "$(cat x)" = local ] || fail "x not back"

# the next fixup from Vim saves and puts back its own files
git reset -q
printf 'A2\n2\n3\nt\n' >a
git add a
# T as the first fixup rewrote it
target=$(git rev-parse HEAD~1)
fixup second
[ "$(sed -n 1p "$tmp/second")" = true ] || fail "second: $(cat "$tmp/second")"
[ "$(cat x)" = local ] || fail "the second fixup lost x"
[ "$(cat b)" = saved ] || fail "the second fixup lost b"
[ "$(git show HEAD~1:a | head -n 1)" = A2 ] || fail "a2 not in T"
! git rev-parse -q --verify refs/worktree/carve/worktree >/dev/null ||
	fail "the second fixup did not release its own files"
exit 0
