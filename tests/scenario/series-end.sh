#!/bin/sh
# SPDX-License-Identifier: MIT
# The series ends at the newest published commit: one a tag or a
# remote-tracking branch has, unless all the remote branches that have it
# match carve.rewritableRemote. Tags and the remote's default branch
# always count. A tag on a release branch that moved on ends it too, as
# a gdb release tag did, where the series ran down 298 released commits.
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

# a push of yours ends it too, as nothing says it may be rewritten
git update-ref refs/remotes/origin/ci HEAD~1
series origin/ci "mine 3"

# unless a pattern says so, as the only remote branch that has them
git config --add carve.rewritableRemote 'origin/c*'
series net/main "mine 3" "mine 2" "mine 1"
git config --unset-all carve.rewritableRemote
git config --add carve.rewritableRemote refs/remotes/origin/ci
series net/main "mine 3" "mine 2" "mine 1"

# another branch with the same commit keeps it published
git update-ref refs/remotes/net/other HEAD~1
series net/other "mine 3"
git update-ref -d refs/remotes/net/other

# the branch you started from moved on: its commit stays published
git update-ref -d refs/remotes/net/main
git checkout -q -b moved HEAD~3
echo x >x
(GIT_COMMITTER_EMAIL=them@x && export GIT_COMMITTER_EMAIL && commit_all later)
git update-ref refs/remotes/net/rel HEAD
git checkout -q -
series published "mine 3" "mine 2" "mine 1"
git update-ref -d refs/remotes/net/rel
git update-ref refs/remotes/net/main HEAD~3

# the default branch always, a pattern that takes it in or not
git config --add carve.rewritableRemote 'origin/*'
git update-ref refs/remotes/origin/main HEAD~1
series origin/main "mine 3"
git update-ref refs/remotes/origin/main HEAD~4
git config --unset-all carve.rewritableRemote

# a tag on the release branch that moved on, light or annotated
git config --add carve.rewritableRemote origin/ci
git tag v1 HEAD~2
series v1 "mine 3" "mine 2"
git tag -d v1 >/dev/null
git tag -a -m "release" v2 HEAD~1
series v2 "mine 3"
git tag -d v2 >/dev/null

# A-B-C-D-E-F-G: v1.0 at B, origin/ci at E (rewritable), the default
# branch at A. C to G are yours to rewrite, B is not. Someone's branch
# at C ends it there.
new_repo
for c in A B C D E F G; do
	echo "$c" >"$c"
	commit_all "$c"
done
git update-ref refs/remotes/origin/main HEAD~6
git symbolic-ref refs/remotes/origin/HEAD refs/remotes/origin/main
git tag v1.0 HEAD~5
git update-ref refs/remotes/origin/ci HEAD~2
git config carve.rewritableRemote 'origin/ci'
series v1.0 G F E D C
git update-ref refs/remotes/net/x HEAD~4
series net/x G F E D
git update-ref -d refs/remotes/net/x

# without any remote a tag still ends it
git update-ref -d refs/remotes/origin/ci
git symbolic-ref -d refs/remotes/origin/HEAD
git update-ref -d refs/remotes/origin/main
git tag v2.0 HEAD~1
serve_one '{"op":"series"}'
_got=$(grep -o '"subject":"[^"]*"' "$tmp/out" | sed 's/.*:"//; s/"$//' |
	tr '\n' ' ')
[ "$_got" = "G " ] || fail "without a remote the series is '$_got', not 'G '"
exit 0
