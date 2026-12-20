#!/bin/sh
# SPDX-License-Identifier: MIT
# make in Linux containers (Docker) on the work tree as it is, uncommitted
# changes too. Each image is a release of Ubuntu or Debian, and with it a
# git: ubuntu:24.04 has git 2.43, without git replay, so that every change
# of the series goes through the rebase, debian:trixie has git 2.47, where
# squash and absorb still do, and ubuntu:26.04 has git 2.53, where they go
# without it. CI runs the same.
#
#   tests/linux/run.sh [-i image]... [-c cc]... [-g ref] [make arguments]
#
# -g builds a git of git's own repository instead of the image's: latest
# (the newest release), master, or a tag such as v2.26.0. The image is
# then ubuntu:24.04 unless given. Its commit is a build argument, so
# Docker builds each commit once.
#
# The images are ubuntu:24.04, debian:trixie and ubuntu:26.04 unless
# given, the compilers
# gcc and clang, and make runs check unless given its arguments, such as
# "check SANITIZE=1" or torture. Every image and compiler runs, and the
# exit status says whether all passed.
#
# CARVE_DOCKER_MIRROR names a registry that mirrors Docker Hub, such as
# mirror.gcr.io, tried for the base image before Docker Hub, which CI
# meets with its rate limit (429). A build that fails is tried once more
# after a pause. CARVE_DOCKER_CACHE=gha takes the layers from the cache
# of GitHub Actions and saves them there (docker buildx), a cache for
# each image, git and architecture. The layers follow the base image and
# the Dockerfile, so a new one of either builds again. The git of a -g
# build is checked in the container on every run, also from the cache.
set -e
dir=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$dir/../.." && pwd)
# The .git of a linked worktree is a file naming a path of this machine,
# which the container has not, so every git there would fail.
if [ -f "$top/.git" ]; then
	echo "linux: $top is a linked worktree, run from the main one" >&2
	exit 2
fi
images=
ccs=
ref=
while [ $# -gt 0 ]; do
	case $1 in
	-i) images="$images $2"; shift 2 ;;
	-c) ccs="$ccs $2"; shift 2 ;;
	-g) ref=$2; shift 2 ;;
	--) shift; break ;;
	-*) echo "usage: $0 [-i image]... [-c cc]... [-g ref] [make arguments]" >&2
	    exit 2 ;;
	*) break ;;
	esac
done
upstream=https://github.com/git/git
commit=
if [ -n "$ref" ]; then
	[ -n "$images" ] || images=ubuntu:24.04
	if [ "$ref" = latest ]; then
		# the newest release, no -rc
		ref=v$(git ls-remote --tags --refs "$upstream" 'v*' |
			sed -n 's,.*refs/tags/v\([0-9.]*\)$,\1,p' |
			sort -t. -k1,1n -k2,2n -k3,3n | tail -n 1)
	fi
	# a tag's commit, not the tag
	commit=$(git ls-remote "$upstream" "refs/tags/$ref^{}" | cut -f1)
	[ -n "$commit" ] || commit=$(git ls-remote "$upstream" \
		"refs/tags/$ref" "refs/heads/$ref" | head -n 1 | cut -f1)
	[ -n "$commit" ] || {
		echo "linux: no $ref in $upstream" >&2
		exit 2
	}
	echo "== git $ref ($commit)"
fi
[ -n "$images" ] || images="ubuntu:24.04 debian:trixie ubuntu:26.04"
[ -n "$ccs" ] || ccs="gcc clang"
[ $# -gt 0 ] || set -- check
command -v docker >/dev/null 2>&1 || {
	echo "linux: docker is not installed" >&2
	exit 2
}
docker info >/dev/null 2>&1 || {
	echo "linux: the Docker daemon is not running" >&2
	exit 2
}

# the work tree and the repository, without what git ignores
pack() {
	cd "$top"
	{ echo .git; git ls-files -co --exclude-standard; } |
		COPYFILE_DISABLE=1 tar -cf - -T -
}

# the version a -g build of a tag has, as git --version says it
want_git=
case $ref in
v[0-9]*) want_git="git version ${ref#v}" ;;
esac

# build <tag> <base>: the image, from the cache of GitHub Actions with
# CARVE_DOCKER_CACHE=gha
build() {
	if [ "$CARVE_DOCKER_CACHE" = gha ]; then
		_scope=$(echo "$2" | tr ':/' '--')-$(uname -m)${commit:+-git-$commit}
		# the steps on stderr, CACHED for each layer from the cache
		docker buildx build --progress=plain --load -t "$1" \
			--build-arg BASE="$2" \
			--build-arg GIT_COMMIT="$commit" \
			--cache-from "type=gha,scope=$_scope" \
			--cache-to "type=gha,mode=max,scope=$_scope" "$dir"
	else
		docker build -q -t "$1" --build-arg BASE="$2" \
			--build-arg GIT_COMMIT="$commit" "$dir"
	fi
}

# make_image <tag> <image>: build it from the mirror, else from Docker Hub,
# which is tried again after a pause
make_image() {
	if [ -n "$CARVE_DOCKER_MIRROR" ] &&
		build "$1" "$CARVE_DOCKER_MIRROR/library/$2" >/dev/null; then
		return 0
	fi
	build "$1" "$2" >/dev/null && return 0
	echo "linux: building $2 failed, once more in a minute" >&2
	sleep 60
	build "$1" "$2" >/dev/null
}

failed=
for image in $images; do
	tag=git-carve-linux:$(echo "$image" | tr ':/' '--')${commit:+-git-$commit}
	make_image "$tag" "$image"
	for cc in $ccs; do
		echo "== $image $cc: make $*"
		# no kernel checkout there, and times unlike those of the
		# baselines
		if pack | docker run -i --rm -e CC="$cc" \
			-e CARVE_SKIP_TOOLS=kernel -e KPI_TIMES=0 -e TORTURE_STEPS \
			-e WANT_GIT="$want_git" "$tag" sh -c '
			mkdir w && cd w &&
			tar -xf - --warning=no-unknown-keyword &&
			git --version && "$CC" --version | head -1 &&
			if [ -n "$WANT_GIT" ] &&
				[ "$(git --version)" != "$WANT_GIT" ]; then
				echo "linux: not $WANT_GIT" >&2
				exit 1
			fi &&
			make -s "$@"' sh "$@"; then
			echo "== $image $cc: passed"
		else
			echo "== $image $cc: FAILED"
			failed="$failed $image/$cc"
		fi
	done
done
[ -z "$failed" ] || {
	echo "linux: failed:$failed" >&2
	exit 1
}
