#!/bin/sh
# SPDX-License-Identifier: MIT
# tests/run.sh fails a test that runs past CARVE_TEST_TIMEOUT instead of
# waiting for it: its log lists its processes, the tmux server it started
# among them, every one of them is gone afterwards, the other tests still
# run, and the run fails. Where ps lists nothing the test and its tmux
# server are killed all the same, and a tmux that does not answer holds
# up nothing.
top=$(cd "$(dirname "$0")/../.." && pwd)
. "$(dirname "$0")/../lib.sh"
new_repo

mark=9$$1
# a child that holds the test's output open forever, and a tmux server
cat >"$tmp/hang.sh" <<EOF
sleep $mark | cat
EOF
if command -v tmux >/dev/null 2>&1; then
	cat >"$tmp/hang.sh" <<EOF
tmux -L carve-test-\$\$-1 -f /dev/null new-session -d "sleep ${mark}2"
sleep $mark | cat
EOF
fi
echo 'exit 0' >"$tmp/ok.sh"

CARVE_TEST_TIMEOUT=2 CARVE_TEST_TIMES="$tmp/times" JOBS=2 \
	sh "$top/tests/run.sh" t "$tmp/hang.sh" "$tmp/ok.sh" >"$tmp/out" 2>&1 &&
	fail "the run passed: $(cat "$tmp/out")"
grep -q 'FAIL  t/hang.sh (timed out after' "$tmp/out" ||
	fail "no timeout: $(cat "$tmp/out")"
grep -q 'PASS  t/ok.sh' "$tmp/out" || fail "the other test: $(cat "$tmp/out")"
grep -q 't: 1 passed, 1 failed' "$tmp/out" || fail "counts: $(cat "$tmp/out")"
grep -q 'TIMEOUT: still running after 2 s' "$tmp/out" ||
	fail "no process list: $(cat "$tmp/out")"
grep -q "sleep $mark\$" "$tmp/out" || fail "the child not listed: $(cat "$tmp/out")"
if command -v tmux >/dev/null 2>&1; then
	grep -q "sleep ${mark}2" "$tmp/out" ||
		fail "the tmux server's process not listed: $(cat "$tmp/out")"
fi
assert_eq "$(pgrep -f "sleep $mark" | wc -l | tr -d ' ')" 0

# ps that fails and tmux that hangs: the test still ends, by its pid
mkdir "$tmp/bin"
printf '#!/bin/sh\nexit 1\n' >"$tmp/bin/ps"
real_tmux=$(command -v tmux || echo tmux)
cat >"$tmp/bin/tmux" <<EOF
#!/bin/sh
case "\$*" in *display-message*) exec sleep ${mark}3 ;; esac
exec "$real_tmux" "\$@"
EOF
chmod +x "$tmp/bin/ps" "$tmp/bin/tmux"
echo "exec sleep ${mark}4" >"$tmp/alone.sh"
PATH="$tmp/bin:$PATH" CARVE_TEST_TIMEOUT=2 CARVE_TEST_TIMES="$tmp/times" \
	JOBS=1 sh "$top/tests/run.sh" t "$tmp/alone.sh" >"$tmp/out" 2>&1 &&
	fail "the run without ps passed: $(cat "$tmp/out")"
grep -q 'FAIL  t/alone.sh (timed out after' "$tmp/out" ||
	fail "no timeout without ps: $(cat "$tmp/out")"
assert_eq "$(pgrep -f "sleep ${mark}4" | wc -l | tr -d ' ')" 0
if command -v tmux >/dev/null 2>&1; then
	cat >"$tmp/alone.sh" <<EOF
"$real_tmux" -L carve-test-\$\$-1 -f /dev/null new-session -d "sleep ${mark}5"
exec sleep ${mark}4
EOF
	PATH="$tmp/bin:$PATH" CARVE_TEST_TIMEOUT=2 \
		CARVE_TEST_TIMES="$tmp/times" JOBS=1 \
		sh "$top/tests/run.sh" t "$tmp/alone.sh" >"$tmp/out" 2>&1 &&
		fail "the run with a hanging tmux passed: $(cat "$tmp/out")"
	grep -q 'FAIL  t/alone.sh (timed out after' "$tmp/out" ||
		fail "no timeout with a hanging tmux: $(cat "$tmp/out")"
	assert_eq "$(pgrep -f "sleep ${mark}[345]" | wc -l | tr -d ' ')" 0
fi
exit 0
