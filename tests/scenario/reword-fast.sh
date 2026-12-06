#!/bin/sh
# SPDX-License-Identifier: MIT
# A new message for an older commit goes without a rebase (git replay, git
# 2.44 and newer) and makes the very commits the rebase makes: the same
# ids, as the dates are fixed here, with the message cleaned up as git
# commit does it, signed off with carve.signoff, and from the editor when
# no message is given. The index and the work tree stay as they were.
# Where git commit would do more (a hook of yours, commit.cleanup), the
# rebase does it as before, and an empty message changes nothing.
. "$(dirname "$0")/../lib.sh"
new_repo

need_git_replay
state_of=series_state

i=1; while [ $i -le 20 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
edit "l 5" "l 5 P1"; commit_all P1
edit "l 10" "l 10 P2"; commit_all P2
edit "l 15" "l 15 P3"; commit_all P3
src=$(pwd)

# editors: one that writes a new message with a comment, one that adds a
# line to what is there, one that empties it
printf '#!/bin/sh\nprintf "edited  \\n\\n\\n# a comment\\nbody\\n" >"$1"\n' \
	>"$tmp/ed-new"
printf '#!/bin/sh\necho "more   " >>"$1"\n' >"$tmp/ed-add"
printf '#!/bin/sh\nprintf "# only a comment\\n" >"$1"\n' >"$tmp/ed-empty"
chmod +x "$tmp/ed-new" "$tmp/ed-add" "$tmp/ed-empty"

# series_state <dir>: HEAD, every message of the series, the index, the files
# shellcheck disable=SC2329 # called by same_as_rebase
series_state() {
	(cd "$1" && git rev-parse HEAD && git log --format=%B%an%ad &&
		git write-tree && git status --porcelain && cat a.c b.c 2>/dev/null)
}

# went <name> fast|rebase: how the last same_as_rebase did it
went() {
	if grep -q ' git replay ' "$tmp/trace" &&
		! grep -q ' git rebase ' "$tmp/trace"; then
		[ "$2" = fast ] || fail "$1: no rebase ran"
	else
		[ "$2" = rebase ] || fail "$1: not without a rebase"
	fi
}

dirty='echo "l 1 mine" >>a.c && echo staged >b.c && git add b.c'
for setup in : "$dirty"; do
	same_as_rebase "plain ($setup)" "$setup" reword HEAD~2 -m "a new subject"
	went "plain ($setup)" fast
done
same_as_rebase "whitespace" : reword HEAD~1 -m "

  subject   


body  
#define kept


"
went "whitespace" fast
same_as_rebase "signoff" 'git config carve.signoff true' reword HEAD~2 -m "signed"
went "signoff" fast
same_as_rebase "editor" 'GIT_EDITOR=$tmp/ed-new; export GIT_EDITOR' reword HEAD~1
went "editor" fast
same_as_rebase "editor adds" 'GIT_EDITOR=$tmp/ed-add; export GIT_EDITOR' reword HEAD~2
went "editor adds" fast
same_as_rebase "editor signs off" \
	'git config carve.signoff true; GIT_EDITOR=$tmp/ed-add; export GIT_EDITOR' \
	reword HEAD~2
went "editor signs off" fast

# what git commit does besides, through the rebase
hook='mkdir -p .git/hooks && printf "#!/bin/sh\necho hooked >>\"\$1\"\n" \
	>.git/hooks/commit-msg && chmod +x .git/hooks/commit-msg'
same_as_rebase "commit-msg hook" "$hook" reword HEAD~2 -m "with a hook"
went "commit-msg hook" rebase
(cd "$tmp/fast" && git log -1 --format=%B HEAD~2 | grep -q hooked) ||
	fail "the commit-msg hook did not run"
same_as_rebase "commit.cleanup" 'git config commit.cleanup verbatim' \
	reword HEAD~2 -m "verbatim  "
went "commit.cleanup" rebase

# an empty message changes nothing
rm -rf "$tmp/one" && cp -R "$src" "$tmp/one" && cd "$tmp/one" || fail cd
before=$(series_state .)
GIT_EDITOR=$tmp/ed-empty carve reword HEAD~1 2>"$tmp/err" &&
	fail "an empty message was taken"
grep -q "empty" "$tmp/err" || fail "says $(cat "$tmp/err")"
[ "$before" = "$(series_state .)" ] || fail "an empty message changed things"

# undo gives the old commits back
carve reword HEAD~2 -m "to undo" >/dev/null || fail "reword"
carve undo >/dev/null || fail "undo"
[ "$before" = "$(series_state .)" ] || fail "undo did not give it back"
exit 0
