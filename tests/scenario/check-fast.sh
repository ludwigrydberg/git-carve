#!/bin/sh
# SPDX-License-Identifier: MIT
# tools/check-fast.sh chooses the tests of the changed paths from a map
# of which tests ran which files, and runs all of make check when in
# doubt. A test of the map that make check no longer has is left out: a
# map older than the tree named it, and the runner refused the whole run.
top=$(cd "$(dirname "$0")/../.." && pwd)
. "$(dirname "$0")/../lib.sh"
new_repo

cat >"$tmp/map" <<'EOF'
# commit 0123456789abcdef
scenario:tests/scenario/undo.sh src/ops/undo.c src/base/util.c
ui:tests/ui/gone.sh src/ops/undo.c
ui:tests/ui/undo.sh src/ops/undo.c src/ui/actions/act_undo.c
ui:tests/ui/panes.sh src/ui/draw/frame.c
EOF
# choose <path>...: what it chooses for the paths
choose() {
	printf '%s\n' "$@" >"$tmp/paths"
	sh "$top/tools/check-fast.sh" --dry-run --map "$tmp/map" \
		--paths "$tmp/paths" >"$tmp/out" 2>&1 || fail "check-fast: $(cat "$tmp/out")"
}
# chose <spec> / not <spec>: it chose the test or not
chose() { grep -q "^  $1 " "$tmp/out" || fail "$1 not chosen: $(cat "$tmp/out")"; }
not() { grep -q "^  $1 " "$tmp/out" && fail "$1 chosen: $(cat "$tmp/out")"; }
falls_back() {
	grep -q "all of make check: $1" "$tmp/out" ||
		fail "not all of make check for '$1': $(cat "$tmp/out")"
}

choose src/ops/undo.c
chose scenario:tests/scenario/undo.sh
chose ui:tests/ui/undo.sh
not ui:tests/ui/gone.sh
chose scenario:tests/scenario/structure.sh
chose unit:tests/unit/test_undo
chose scenario:tests/scenario/ui-matrix.sh
not ui:tests/ui/tour.sh

# a header: the tests of the files that include it
choose src/ops/undo.h
chose scenario:tests/scenario/undo.sh

# the UI: the interaction set too
choose src/ui/actions/act_undo.c
chose ui:tests/ui/undo.sh
chose ui:tests/ui/tour.sh
not scenario:tests/scenario/undo.sh

choose vim/autoload/carve/actions.vim
chose ui:tests/ui/vim-parity.sh
chose ui:tests/ui/tour.sh
not unit:tests/unit/test_undo

# the drawing every pane goes through: every UI test
choose src/ui/draw/frame.c
chose ui:tests/ui/stage.sh
chose ui:tests/ui/vim-series.sh
not scenario:tests/scenario/undo.sh
choose src/ui/actions/act_undo.c
not ui:tests/ui/stage.sh

# the UI test matrix: its check
choose tests/ui/matrix.txt
chose scenario:tests/scenario/ui-matrix.sh
not ui:tests/ui/tour.sh

# a test: that test, a helper: the tests that source it
choose tests/ui/undo.sh
chose ui:tests/ui/undo.sh
not scenario:tests/scenario/undo.sh
choose tests/lib-ops.sh
chose scenario:tests/scenario/rollback.sh@1/3
not ui:tests/ui/undo.sh

# the data of a test: that test
choose tests/scenario/data/release-ready/jobs-failed.json
chose scenario:tests/scenario/release-ready.sh
not scenario:tests/scenario/undo.sh

# in doubt all of it
choose src/read/diff.c
falls_back "src/read/diff.c is in no test of the map"
choose Makefile
falls_back "no rule for Makefile"
choose tests/run.sh
falls_back "tests/run.sh runs every test"
choose tests/ui/nothing.sh
falls_back "tests/ui/nothing.sh is no test of make check"
choose .gitignore
falls_back "nothing chosen"
exit 0
