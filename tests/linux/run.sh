#!/bin/sh
# SPDX-License-Identifier: MIT
# make in Linux containers (Docker) on the work tree as it is, uncommitted
# changes too. Each image is a release of Ubuntu or Debian, and with it a
# git: ubuntu:24.04 has git 2.43, without git replay, so that every change
# of the series goes through the rebase, debian:trixie has git 2.47, where
# squash and absorb still do, and ubuntu:26.04 has git 2.53, where they go
# without it. CI runs the same.
#
#   tests/linux/run.sh [-i image]... [-c cc]... [make arguments]
#
# The images are ubuntu:24.04, debian:trixie and ubuntu:26.04 unless
# given, the compilers
# gcc and clang, and make runs check unless given its arguments, such as
# "check SANITIZE=1" or torture. Every image and compiler runs, and the
# exit status says whether all passed.
set -e
dir=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$dir/../.." && pwd)
images=
ccs=
while [ $# -gt 0 ]; do
	case $1 in
	-i) images="$images $2"; shift 2 ;;
	-c) ccs="$ccs $2"; shift 2 ;;
	--) shift; break ;;
	-*) echo "usage: $0 [-i image]... [-c cc]... [make arguments]" >&2
	    exit 2 ;;
	*) break ;;
	esac
done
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

failed=
for image in $images; do
	tag=git-carve-linux:$(echo "$image" | tr ':/' '--')
	docker build -q -t "$tag" --build-arg BASE="$image" "$dir" >/dev/null
	for cc in $ccs; do
		echo "== $image $cc: make $*"
		# no kernel checkout there, and times unlike those of the
		# baselines
		if pack | docker run -i --rm -e CC="$cc" \
			-e CARVE_SKIP_TOOLS=kernel -e KPI_TIMES=0 "$tag" sh -c '
			mkdir w && cd w &&
			tar -xf - --warning=no-unknown-keyword &&
			git --version && "$CC" --version | head -1 &&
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
