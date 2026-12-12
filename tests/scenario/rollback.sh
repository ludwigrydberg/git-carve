#!/bin/sh
# SPDX-License-Identifier: MIT
# A git that fails in the middle of an operation. Each git process an
# operation starts fails in turn, in each of the ways of ROLLBACK_MODES:
# fail (exit 1 before it runs), signal (killed before it runs, as by the
# OOM killer) and partial (it runs and changes what it changes, but its
# output stops after the first line and it exits 1). Afterwards the
# repository is as it was (HEAD, index, work tree, no state left), or the
# operation is in progress and abort brings it back exactly. make check
# has fail, make torture all three. The operations are those of crash.sh (lib-ops.sh).
. "$(dirname "$0")/../lib-ops.sh"
ops_template

# the n-th git of a command run with FAIL_AT=n fails as FAIL_MODE says
git_shim '
if [ -n "${FAIL_AT:-}" ]; then
	n=$(($(cat "$FAIL_COUNT" 2>/dev/null || echo 0) + 1))
	echo "$n" >"$FAIL_COUNT"
	if [ "$n" = "$FAIL_AT" ]; then
		echo "$*" >"$FAIL_COUNT.git"
		case ${FAIL_MODE:-fail} in
		signal) kill -KILL $$ ;;
		partial)
			# one that answers as it is asked (cat-file --batch,
			# mktree --batch, merge-tree --stdin) dies instead
			case " $* " in
			*" --batch"* | *" merge-tree --stdin "*) kill -KILL $$ ;;
			esac
			"'"$(command -v git)"'" "$@" >"$FAIL_COUNT.out"
			head -n 1 "$FAIL_COUNT.out"
			echo "fatal: injected failure after the work" >&2
			exit 1 ;;
		esac
		echo "fatal: injected failure" >&2
		exit 1
	fi
fi'

# check <name> <prepare> <command...>: every git of the command failing
# in turn leaves the repository as it was, or abort brings it back (or,
# when the command is an abort, finishes it), or the operation is done
# (perhaps after the recovery its error names), or it did nothing and
# said what failed (absorb leaves a hunk it cannot blame where it is).
# Each check works in its own directory $_w.
check() {
	_name=$1 _prep=$2
	shift 2
	_w=$(mktemp -d "$tmp/check.XXXXXX") || fail "mktemp"
	fresh "$_bp"
	_orig=$(state)
	fresh "$_prep"
	"$@" >/dev/null 2>&1 || fail "$_name: fails without a failing git"
	_done=$(state)
	_points=0
	for _mode in ${ROLLBACK_MODES:-fail signal partial}; do
		check_mode "$@"
	done
	echo "$_name: $_points points of failure (${ROLLBACK_MODES:-fail signal partial})"
}

# check_mode <command...>: the points of check in mode $_mode
check_mode() {
	_n=1
	while :; do
		fresh "$_prep"
		_before=$(state)
		rm -f "$_w/count" "$_w/count.git"
		FAIL_AT=$_n FAIL_COUNT=$_w/count FAIL_MODE=$_mode "$@" \
			>"$_w/err" 2>&1
		_rc=$?
		_ran=$(cat "$_w/count" 2>/dev/null || echo 0)
		# the command ran out of git before the n-th, all points
		# are done
		[ "$_ran" -lt "$_n" ] && break
		_now=$(state)
		if [ $_rc = 0 ]; then
			# done, as before with the failure said, or done with
			# the files from before still saved to put back, or done
			# with the index or the work tree left as it was and
			# said so
			[ "$_now" = "$_done" ] ||
				{ [ "$_now" = "$_before" ] &&
				  grep -q failed "$_w/err"; } ||
				{ _put=$(sed -n 's/.*(run \(git restore .*\) to put them back).*/\1/p' \
					"$_w/err") &&
				  [ -n "$_put" ] &&
				  eval "$_put" &&
				  git update-ref -d refs/worktree/carve/worktree &&
				  [ "$(state)" = "$_done" ]; } ||
				done_but_said "$_w/err" ||
				fail "$_name, git $_n failing ($_mode): succeeded, but not done
$(cat "$_w/err")"
		elif grep -q 'restore it with git restore' "$_w/err"; then
			git restore --source=refs/worktree/carve/worktree \
				--worktree -- . || fail "$_name: recovery failed"
			[ "$(state)" = "$_done" ] ||
				fail "$_name, git $_n failing ($_mode): not done after the recovery
$(cat "$_w/err")"
		elif [ "$_now" != "$_before" ]; then
			carve abort >/dev/null 2>&1 ||
				carve split --abort >/dev/null 2>&1
			_now=$(state)
			[ "$_now" = "$_before" ] || [ "$_now" = "$_done" ] ||
				{ [ -n "$_back" ] && [ "$_now" = "$_orig" ]; } ||
				fail "$_name, git $_n failing ($_mode): not as before, not after abort either
git:    $(cat "$_w/count.git")
before: $_before
after:  $(state)
$(cat "$_w/err")"
		fi
		_n=$((_n + 1))
		_points=$((_points + 1))
		[ $_n -le 80 ] || fail "$_name: more than 80 git processes"
	done
}

# the checks run side by side, each its output in $tmp/out.<n>
_k=0
_pids=
bg() {
	_k=$((_k + 1))
	(check "$@") >"$tmp/out.$_k" 2>&1 &
	_pids="$_pids $!"
}

# the operations of crash.sh, this part of them
i=0
while [ $i -lt "$OPS" ]; do
	if op_mine $i; then
		op $i
		# shellcheck disable=SC2086
		bg "$_o" "$_p" $_c
	fi
	i=$((i + 1))
done
# with an edit of your own, so the files are put back after it
if op_mine 0; then
	_back='' _bp=:
	bg "squash, an edit of yours" 'edit "l 5" "l 5 x"; carve stage-file a.c &&
		git commit -q --fixup HEAD~2 && edit "l 38" "l 38 mine"' \
		carve squash
	bg "squash into, an edit of yours" 'edit "l 5" "l 5 x"; git commit -q -am extra &&
		edit "l 38" "l 38 mine"' carve squash-into HEAD~3 HEAD
fi

_bad=0
_k=0
for _p in $_pids; do
	_k=$((_k + 1))
	wait "$_p" || _bad=1
	cat "$tmp/out.$_k"
done
[ $_bad = 0 ] || fail "a git failing left the repository broken"
exit 0
