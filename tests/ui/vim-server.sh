#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin and a server that does not answer in time: the request
# stays pending and the server goes on with it, nothing else is sent
# until its answer comes (matched by its id), and the answer reaches the
# view then. With git-carve-serve and a slow post-commit hook the commit
# made meanwhile is one undo entry, which one undo takes back, also when
# Vim quits while the server commits. An answer that comes in two parts
# is read whole.
. "$(dirname "$0")/../lib.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
SERVE=$TESTS_DIR/../git-carve-serve
new_repo
plugin=$(cd "$TESTS_DIR/../vim" && pwd)

# a stub that holds back the answer to a change, its answers with the id
# of their request
cat >"$tmp/stub" <<EOF2
#!/bin/sh
log=$tmp/stub.log
while IFS= read -r line; do
	echo "\$line" >>"\$log"
	id=\$(echo "\$line" | sed 's/.*"id":"\\([0-9]*\\)".*/\\1/')
	case \$line in
	*hello*) echo "{\"ok\":true,\"id\":\"\$id\",\"carve\":1,\"version\":\"stub\",\"top\":\"$PWD\"}" ;;
	*stage*) sleep 2; echo "{\"ok\":true,\"id\":\"\$id\",\"msg\":\"LATE\"}" ;;
	*halves*) printf '{"ok":true,"id":"%s",' "\$id"; sleep 1
		echo '"msg":"WHOLE"}' ;;
	*) echo "{\"ok\":true,\"id\":\"\$id\",\"msg\":\"NEW\"}" ;;
	esac
done
EOF2
chmod +x "$tmp/stub"

cat >"$tmp/stub.vim" <<EOF2
vim9script
import autoload 'carve/server.vim'
g:carve_serve = '$tmp/stub'
var top = server.Open('$PWD').top
# short only once the server is open: its start may be slow (sanitizers)
g:carve_timeout = 300
var done: list<string> = []
server.WhenDone(top, (op, a) => add(done, op .. ' ' .. get(a, 'msg', '')))
var a = server.Request(top, {op: 'stage', paths: ['f'], sels: ['n1']})
var b = server.Request(top, {op: 'status'})
# until the late answer came, at most a minute (no fixed time)
var n = 0
while empty(done) && n < 600
  sleep 100m
  n += 1
endwhile
# the short timeout was for the first request only
g:carve_timeout = 60000
var c = server.Request(top, {op: 'status'})
writefile([string(get(a, 'lost', false)), string(get(b, 'busy', false)),
  join(done), get(c, 'msg', '')], '$tmp/out')
writefile(split(execute('messages'), "\n"), '$tmp/messages')
qa!
EOF2
vim -Nu NONE -es --cmd "set rtp^=$plugin" -S "$tmp/stub.vim" ||
	fail "vim exited with $?: $(cat "$tmp/out" "$tmp/messages" 2>/dev/null)"
[ "$(sed -n 1p "$tmp/out")" = true ] || fail "no timeout: $(cat "$tmp/out")"
[ "$(sed -n 2p "$tmp/out")" = true ] || fail "not busy while pending: $(cat "$tmp/out")"
[ "$(sed -n 3p "$tmp/out")" = "stage LATE" ] || fail "the late answer: $(cat "$tmp/out")"
[ "$(sed -n 4p "$tmp/out")" = NEW ] || fail "after it: $(cat "$tmp/out")"
[ "$(grep -c hello "$tmp/stub.log")" = 1 ] || fail "a second server: $(cat "$tmp/stub.log")"
[ "$(grep -c stage "$tmp/stub.log")" = 1 ] || fail "the change was sent again: $(cat "$tmp/stub.log")"
[ "$(grep -c status "$tmp/stub.log")" = 1 ] ||
	fail "a request was sent while one was pending: $(cat "$tmp/stub.log")"

# the view closed and opened again while a change is pending: the second
# change is not sent until the first is answered
: >"$tmp/stub.log"
cat >"$tmp/reopen.vim" <<EOF2
vim9script
import autoload 'carve/server.vim'
g:carve_serve = '$tmp/stub'
var top = server.Open('$PWD').top
g:carve_timeout = 300
var a = server.Request(top, {op: 'stage', paths: ['f'], sels: ['n1']})
server.Stop(top)
top = server.Open('$PWD').top
var b = server.Request(top, {op: 'stage', paths: ['g'], sels: ['n1']})
# asked again while the late answer is pending (a busy request is not
# sent), at most a minute, with the normal timeout
g:carve_timeout = 60000
var c = server.Request(top, {op: 'status'})
var n = 0
while get(c, 'busy', false) && n < 600
  sleep 100m
  n += 1
  c = server.Request(top, {op: 'status'})
endwhile
writefile([string(get(a, 'lost', false)), string(get(b, 'busy', false)),
  get(c, 'msg', '')], '$tmp/out')
qa!
EOF2
vim -Nu NONE -es --cmd "set rtp^=$plugin" -S "$tmp/reopen.vim" ||
	fail "vim exited with $?: $(cat "$tmp/out" 2>/dev/null)"
[ "$(sed -n 1p "$tmp/out")" = true ] || fail "reopen, no timeout: $(cat "$tmp/out")"
[ "$(sed -n 2p "$tmp/out")" = true ] ||
	fail "reopened, a second change was not refused: $(cat "$tmp/out")"
[ "$(sed -n 3p "$tmp/out")" = NEW ] || fail "reopened, after it: $(cat "$tmp/out")"
[ "$(grep -c '"op":"stage"\|"stage"' "$tmp/stub.log")" = 1 ] ||
	fail "a second change was sent while the first was pending: $(cat "$tmp/stub.log")"

# git-carve-serve with a slow post-commit hook: the commit made after the
# timeout is one undo entry
printf 'a\n' >f
commit_all base
printf 'a\nb\n' >f
git add f
head=$(git rev-parse HEAD) index=$(git write-tree)
printf '#!/bin/sh\nsleep 2\n' >.git/hooks/post-commit
chmod +x .git/hooks/post-commit
cat >"$tmp/real.vim" <<EOF2
vim9script
import autoload 'carve/server.vim'
g:carve_serve = '$SERVE'
var top = server.Open('$PWD').top
# short only once the server is open: its start may be slow (sanitizers)
g:carve_timeout = 300
var done: list<string> = []
server.WhenDone(top, (op, a) => add(done, op .. ' ' .. string(get(a, 'ok', false))))
var a = server.Request(top, {op: 'commit', message: 'drv: b'})
var b = server.Request(top, {op: 'stage-file', paths: ['f']})
# until the late answer came, at most a minute (no fixed time)
var n = 0
while empty(done) && n < 600
  sleep 100m
  n += 1
endwhile
writefile([string(get(a, 'lost', false)), string(get(b, 'busy', false)),
  join(done)], '$tmp/out')
qa!
EOF2
vim -Nu NONE -es --cmd "set rtp^=$plugin" -S "$tmp/real.vim" ||
	fail "vim exited with $?: $(cat "$tmp/out" 2>/dev/null)"
[ "$(sed -n 1p "$tmp/out")" = true ] || fail "the commit did not time out: $(cat "$tmp/out")"
[ "$(sed -n 2p "$tmp/out")" = true ] || fail "not busy while committing: $(cat "$tmp/out")"
[ "$(sed -n 3p "$tmp/out")" = "commit true" ] || fail "the commit's answer: $(cat "$tmp/out")"
[ "$(git log -1 --format=%s)" = "drv: b" ] || fail "no commit"
[ "$(carve undo --list | grep -c commit)" = 1 ] || fail "undo entries: $(carve undo --list)"
rm .git/hooks/post-commit
carve undo >/dev/null || fail "undo"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "undo left HEAD"
[ "$(git write-tree)" = "$index" ] || fail "undo left the index"

# Vim quits while git-carve-serve commits (the post-commit hook waits for
# the test): the server goes on, the commit has its one undo entry
git add f
n=$(carve undo --list | grep -c commit)
mkfifo "$tmp/hook"
printf '#!/bin/sh\nread x <"%s"\n' "$tmp/hook" >.git/hooks/post-commit
chmod +x .git/hooks/post-commit
cat >"$tmp/quit.vim" <<EOF2
vim9script
import autoload 'carve/server.vim'
g:carve_serve = '$SERVE'
var top = server.Open('$PWD').top
g:carve_timeout = 300
var a = server.Request(top, {op: 'commit', message: 'drv: b again'})
writefile([string(get(a, 'lost', false))], '$tmp/out')
qa!
EOF2
vim -Nu NONE -es --cmd "set rtp^=$plugin" -S "$tmp/quit.vim" ||
	fail "vim exited with $?: $(cat "$tmp/out" 2>/dev/null)"
[ "$(cat "$tmp/out")" = true ] || fail "the commit did not time out"
# the hook goes on (a killed one never reads, so not waited for), and the
# server ends once it gave back the lock
echo >"$tmp/hook" &
go=$!
i=0
while [ -e .git/carve/lock ]; do
	i=$((i + 1)) && [ $i -lt 200 ] || fail "the server never finished"
	sleep 0.1
done
kill $go 2>/dev/null
wait $go 2>/dev/null
rm .git/hooks/post-commit
[ "$(git log -1 --format=%s)" = "drv: b again" ] || fail "no commit"
[ "$(carve undo --list | grep -c commit)" = $((n + 1)) ] ||
	fail "no undo entry of the commit: $(carve undo --list)"
carve undo >/dev/null || fail "undo of the commit"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "undo left HEAD"

# an answer that comes in two writes, as a long one can: read whole
cat >"$tmp/halves.vim" <<EOF2
vim9script
import autoload 'carve/server.vim'
g:carve_serve = '$tmp/stub'
var top = server.Open('$PWD').top
var msg = ''
try
  var a = server.Request(top, {op: 'halves'})
  msg = get(a, 'msg', string(a))
catch
  msg = 'error: ' .. v:exception
endtry
writefile([msg], '$tmp/out')
writefile(split(execute('messages'), "\n"), '$tmp/messages')
qa!
EOF2
vim -Nu NONE -es --cmd "set rtp^=$plugin" -S "$tmp/halves.vim" ||
	fail "vim exited with $?: $(cat "$tmp/out" "$tmp/messages" 2>/dev/null)"
[ "$(cat "$tmp/out")" = WHOLE ] ||
	fail "an answer in two parts: $(cat "$tmp/out" "$tmp/messages")"
exit 0
