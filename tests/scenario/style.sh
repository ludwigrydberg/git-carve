#!/bin/sh
# SPDX-License-Identifier: MIT
# The code style, kernel comments and reverse xmas tree declarations
# (tools/style.pl), and clang-format of the version the tree is formatted
# with, which .clang-format names (tools/clang-format.sh finds it). Another
# version formats some lines differently. Without it the test fails,
# unless CARVE_SKIP_TOOLS names clang-format.
. "$(dirname "$0")/../lib.sh"
# before new_repo, which gives HOME and so pip's directory to the test
cf_ok=1
cf=$(cd "$TESTS_DIR/.." && sh tools/clang-format.sh) || cf_ok=0
new_repo
top=$(cd "$TESTS_DIR/.." && pwd)
cd "$top" || fail "cd $top"
files="$(find src -name '*.[ch]' | sort)
$(ls tests/unit/*.c tests/unit/*.h tests/fuzz/*.c tests/fuzz/*.h)"

# one argument per file
# shellcheck disable=SC2086
perl tools/style.pl $files >"$tmp/style" ||
	fail "style (CONTRIBUTING.md):
$(cat "$tmp/style")"

grep -q 'formatted with clang-format [0-9]' .clang-format ||
	fail ".clang-format names no clang-format version"
if [ "$cf_ok" = 1 ]; then
	for f in $files; do
		"$cf" --dry-run --Werror "$f" >/dev/null 2>&1 ||
			echo "$f" >>"$tmp/unformatted"
	done
	[ -s "$tmp/unformatted" ] &&
		fail "not formatted (make format): $(cat "$tmp/unformatted")"
else
	case " ${CARVE_SKIP_TOOLS:-} " in
	*" clang-format "*) echo "style: $cf: formatting not checked" ;;
	*) fail "$cf (or name clang-format in CARVE_SKIP_TOOLS)" ;;
	esac
fi
exit 0
