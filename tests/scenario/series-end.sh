#!/bin/sh
# SPDX-License-Identifier: MIT
# Without an upstream the series ends at the remote's default branch
# (origin/HEAD), or above it at a remote branch with commits of someone
# else's, such as a tree you based your branch on. A remote branch with
# only your commits, such as one pushed for CI, does not end it. Without a
# default branch it ends at every remote branch as before.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo

# series <base> <subjects...>: what git-carve-serve gives as the series
series() {
	_want_base=$1
	shift
	serve_one '{"op":"series"}'
	grep -qF '"ok":true' "$tmp/out" || fail "series: $(cat "$tmp/out")"
	_base=$(grep -o '"base":"[^"]*"' "$tmp/out" | sed 's/.*:"//; s/"$//')
	[ "$_base" = "$_want_base" ] ||
		fail "the series ends at '$_base', not '$_want_base'"
	_got=$(grep -o '"subject":"[^"]*"' "$tmp/out" | sed 's/.*:"//; s/"$//' |
		tr '\n' ' ')
	[ "$_got" = "$* " ] || fail "the series is '$_got', not '$* '"
}

echo a >a
commit_all base
git update-ref refs/remotes/origin/main HEAD
git symbolic-ref refs/remotes/origin/HEAD refs/remotes/origin/main
echo b >b
(GIT_COMMITTER_EMAIL=them@x && export GIT_COMMITTER_EMAIL && commit_all theirs)
git update-ref refs/remotes/net/main HEAD
for n in 1 2 3; do
	echo "$n" >"m$n"
	commit_all "mine $n"
done

# a tree of someone else's ends it
series net/main "mine 3" "mine 2" "mine 1"

# a push of yours does not
git update-ref refs/remotes/origin/ci HEAD~1
series net/main "mine 3" "mine 2" "mine 1"

# a branch with their commit under it, with no branch of theirs left,
# is taken for theirs
git update-ref -d refs/remotes/net/main
series origin/ci "mine 3"

# with only yours since the default branch it is a push of yours
git update-ref -d refs/remotes/origin/ci
git update-ref refs/remotes/origin/main HEAD~3
git update-ref refs/remotes/origin/ci HEAD~1
series origin/main "mine 3" "mine 2" "mine 1"

# your email from the config as well
git config user.email t@t
(unset GIT_COMMITTER_EMAIL &&
	series origin/main "mine 3" "mine 2" "mine 1") || exit 1

# without a default branch every remote branch ends it
git symbolic-ref -d refs/remotes/origin/HEAD
series pushed "mine 3"

# the default branch of the only remote that has one
git symbolic-ref refs/remotes/up/HEAD refs/remotes/origin/main
series origin/main "mine 3" "mine 2" "mine 1"
exit 0
