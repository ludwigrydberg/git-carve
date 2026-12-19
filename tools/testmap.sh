#!/bin/sh
# SPDX-License-Identifier: MIT
# shellcheck disable=SC2013,SC2086  # names and lists split on purpose
# The map of which tests run which source files, for tools/check-fast.sh
# (make testmap). The tests of make check run once on a copy built with
# coverage, each with its counts apart (tests/run.sh, CARVE_TESTMAP_DIR),
# and gcov says which files each ran lines of. The map, .testmap at the
# top, holds a line "<test> <file>..." for each test and the commit it
# was made at. It takes as long as make check. Tests that fail still
# count: what they ran is what they need.
top=$(cd "$(dirname "$0")/.." && pwd)
cd "$top" || exit 1
# shellcheck source=tools/gcov.sh
. tools/gcov.sh
gc=$(gcov_cmd)
[ -n "$gc" ] || { echo "testmap: no gcov or llvm-cov" >&2; exit 2; }

build=$top/testmap.build
counts=$top/testmap.counts
rm -rf "$build" "$counts"
mkdir -p "$build" "$counts" || exit 1
trap 'rm -rf "$build" "$counts"' EXIT
git ls-files -z | xargs -0 tar cf - | (cd "$build" && tar xf -)
(cd "$build" && make -s COVERAGE=1 CFLAGS='-O0 -g' check-build) || exit 1
# TESTMAP_TESTS, some tests of make check only, to try it
tests=${TESTMAP_TESTS:-$(make -s -C "$build" print-check-tests)}
(cd "$build" && CARVE_TESTMAP_DIR=$counts FUZZ_ITERS=200 CRASH_ITERS=8 \
	CRASH_MODES="before step gone" sh tests/run.sh check $tests) \
	>"$top/testmap.log" 2>&1
# A test that failed under the load of all of them (timed out, slower
# with coverage) runs again with fewer at a time, counted from that run.
# A test that still fails counts what it ran.
again=
for name in $(sed -n 's/^FAILED://p' "$top/testmap.log"); do
	d=$counts/$(echo "$name" | tr '/@' '__')
	[ -f "$d/.spec" ] || continue
	again="$again $(cat "$d/.spec")"
	rm -r "$d"
done
if [ -n "$again" ]; then
	echo "testmap: again with 4 at a time:$again"
	(cd "$build" && JOBS=4 CARVE_TESTMAP_DIR=$counts FUZZ_ITERS=200 \
		CRASH_ITERS=8 CRASH_MODES="before step gone" \
		sh tests/run.sh check $again) >>"$top/testmap.log" 2>&1 ||
		echo "testmap: some tests failed again (testmap.log), counted anyway"
fi

# the files a test ran lines of: gcov over its counts, a directory at a
# time, beside the notes of the build
ran() {
	(cd "$build" && find src -name '*.gcno') | while read -r n; do
		d=$(dirname "$n")
		[ -f "$1/${n%.gcno}.gcda" ] || continue
		cp "$build/$n" "$1/$n"
		echo "$d"
	done | sort -u | while read -r d; do
		(cd "$1" && $gc -n -o "$d" "$d"/*.gcda 2>/dev/null) |
			awk '/^File / { f = $2; gsub(/\047/, "", f) }
			/^Lines executed:/ && f ~ /^src\// {
				p = $2; sub(/^executed:/, "", p); sub(/%.*/, "", p)
				if (p + 0 > 0) print f; f = "" }'
	done | sort -u | tr '\n' ' '
}

{
	echo "# the source files each test runs (tools/testmap.sh)"
	echo "# commit $(git rev-parse HEAD)"
	for d in "$counts"/*/; do
		[ -f "$d.spec" ] || continue
		echo "$(cat "$d.spec") $(ran "$d")"
	done
} >"$top/.testmap.new" && mv "$top/.testmap.new" "$top/.testmap"
echo "testmap: $(grep -vc '^#' "$top/.testmap") tests in .testmap"
