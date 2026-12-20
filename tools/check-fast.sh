#!/bin/sh
# SPDX-License-Identifier: MIT
# shellcheck disable=SC2046,SC2086  # lists of tests split on purpose
# The tests a change can affect, run as make check runs them (make
# check-fast). The change is the work tree, untracked files too, against
# BASE (HEAD). What a path selects:
#
#   src/*.c                the tests that ran it (.testmap, make testmap)
#   src/*.h                that of the files that include it, the header too
#   tests/<suite>/<t>      that test; tests/unit and tests/fuzz all of theirs
#   tests/perf/*.txt       the perf tests
#   tests/lib*.sh          the tests that source it
#   tests/scenario/data/<t>/   tests/scenario/<t>.sh
#   tests/linux/, tools/*.allow, .github/   nothing (lint runs at the tip)
#   vim/                   the Vim tests
#   docs/, *.md            the tests that read the documentation
#   .gitignore             nothing
#
# A change of src/ adds the unit tests and the static checks with the UI
# test matrix, one of src/ui/ or vim/ the interaction set
# (tools/interaction-set.txt), and one of the shared input, drawing or
# reloading of state of the TUI (src/ui/base/, src/ui/draw/,
# src/ui/view/state.c, src/ui/view/focus.c) every UI test. In
# doubt it runs all of make check: no map, a path it has no rule for
# (the Makefile, tools/, tests/lib*.sh), a file the map does not know,
# or nothing chosen. --dry-run lists the paths, the tests and why.
# --commit takes the change of that commit instead (check-commits), all
# of make check for a merge. --paths takes the paths of a file
# (tools/check-fast-eval.sh).
#
#   tools/check-fast.sh [--dry-run] [--map <file>] [--commit <c> | <base>]
top=$(cd "$(dirname "$0")/.." && pwd)
cd "$top" || exit 1
dry=
commit=
paths=
map=${CARVE_TESTMAP:-$top/.testmap}
while [ $# -gt 0 ]; do
	case $1 in
	--dry-run) dry=1; shift ;;
	--map) map=$2; shift 2 ;;
	--commit) commit=$2; shift 2 ;;
	--paths) paths=$2; shift 2 ;;
	-*) echo "usage: tools/check-fast.sh [--dry-run] [--map <file>] [--commit <c> | <base>]" >&2
	    exit 2 ;;
	*) break ;;
	esac
done
base=${1:-HEAD}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/carve-fast.XXXXXX") || exit 1
trap 'rm -rf "$tmp"' EXIT

all=$(make -s print-check-tests)
echo "$all" | tr ' ' '\n' >"$tmp/all"
if [ -n "$paths" ]; then
	sort -u "$paths" >"$tmp/paths"
elif [ -n "$commit" ]; then
	base=$commit
	git diff-tree --no-commit-id --name-only -r --root "$commit" |
		sort -u >"$tmp/paths"
else
	{
		git diff --name-only "$base" --
		git ls-files -o --exclude-standard
	} | sort -u >"$tmp/paths"
fi

# full <why>: all of make check
full() {
	echo "check-fast: all of make check: $1"
	[ -n "$dry" ] && exit 0
	exec sh tests/run.sh check $all
}
[ -z "$commit" ] || [ "$(git rev-list --parents -n 1 "$commit" | wc -w)" -le 2 ] ||
	full "$commit is a merge"
[ -s "$tmp/paths" ] || full "no change against $base"
[ -f "$map" ] || full "no map ($map, make testmap)"

# pick <why> <spec>...: tests chosen, a line "<spec> <why>" each
pick() {
	_why=$1
	shift
	for _s in "$@"; do echo "$_s $_why"; done >>"$tmp/chosen"
}
# specs <path>: the tests of make check of a test file, its parts too
specs() { grep -E "^[a-z]+:$1(@|\$)" "$tmp/all"; }
# ran <file>: the tests of the map that ran it, and that make check
# still has
ran() {
	awk -v f="$1" 'NR == FNR { have[$1] = 1; next }
		!/^#/ && ($1 in have) {
			for (i = 2; i <= NF; i++) if ($i == f) { print $1; next } }' \
		"$tmp/all" "$map"
}
# includers <header>: the files of src that include it, through headers
includers() {
	echo "$1" >"$tmp/inc.todo"
	: >"$tmp/inc.done"
	while [ -s "$tmp/inc.todo" ]; do
		_h=$(head -n 1 "$tmp/inc.todo")
		sed 1d "$tmp/inc.todo" >"$tmp/inc.rest"
		mv "$tmp/inc.rest" "$tmp/inc.todo"
		grep -qxF "$_h" "$tmp/inc.done" && continue
		echo "$_h" >>"$tmp/inc.done"
		grep -rlF "#include \"${_h#src/}\"" src | sort >>"$tmp/inc.todo"
	done
	cat "$tmp/inc.done"
}

: >"$tmp/chosen"
# shared_ui <path>: whether a path of the TUI that every pane goes through
shared_ui() {
	case $1 in
	src/ui/base/* | src/ui/draw/* | src/ui/view/state.[ch] | \
		src/ui/view/focus.[ch]) allui=$1 ;;
	esac
}
src='' ui='' allui=''
while read -r p; do
	case $p in
	src/*.c)
		src=1
		case $p in src/ui/*) ui=1 ;; esac
		shared_ui "$p"
		t=$(ran "$p")
		[ -n "$t" ] || full "$p is in no test of the map"
		pick "$p" $t ;;
	src/*.h)
		src=1
		case $p in src/ui/*) ui=1 ;; esac
		shared_ui "$p"
		t=$(includers "$p" | while read -r f; do ran "$f"; done | sort -u)
		[ -n "$t" ] || full "no test of the map runs a file that includes $p"
		pick "$p" $t ;;
	tests/unit/*) pick "$p" $(grep '^unit:' "$tmp/all") ;;
	tests/fuzz/*) pick "$p" $(grep '^fuzz:' "$tmp/all") ;;
	tests/perf/*.txt) pick "$p" $(grep '^perf:' "$tmp/all") ;;
	tests/run.sh) full "$p runs every test" ;;
	tests/lib*.sh)
		pick "$p" $(grep -l "${p#tests/}" tests/*/*.sh |
			while read -r f; do specs "$f"; done) ;;
	tests/scenario/data/*/*)
		d=${p#tests/scenario/data/}
		t=$(specs "tests/scenario/${d%%/*}.sh")
		[ -n "$t" ] || full "$p is the data of no test"
		pick "$p" $t ;;
	tests/ui/matrix.txt) pick "$p" scenario:tests/scenario/ui-matrix.sh ;;
	tests/linux/* | tools/*.allow) ;;
	tests/scenario/*.sh | tests/ui/*.sh | tests/perf/*.sh)
		t=$(specs "$p")
		[ -n "$t" ] || full "$p is no test of make check"
		case $p in tests/ui/*) ui=1 ;; esac
		pick "$p" $t ;;
	vim/*)
		ui=1
		pick "$p" $(grep '^ui:tests/ui/vim-' "$tmp/all") ;;
	docs/* | *.md)
		pick "$p" $(grep -lE 'README|docs/|CONTRIBUTING' tests/scenario/*.sh \
			tests/ui/*.sh | while read -r f; do specs "$f"; done) ;;
	.github/* | .gitignore | LICENSE) ;;
	*) full "no rule for $p" ;;
	esac
done <"$tmp/paths"

if [ -n "$src" ]; then
	pick "a change of src" $(grep '^unit:' "$tmp/all") \
		scenario:tests/scenario/structure.sh scenario:tests/scenario/style.sh \
		scenario:tests/scenario/ui-matrix.sh
fi
if [ -n "$ui" ]; then
	pick "the interaction set" $(grep -v '^#' tools/interaction-set.txt |
		while read -r f; do specs "$f"; done)
fi
[ -z "$allui" ] || pick "$allui is shared by every pane" $(grep '^ui:' "$tmp/all")
[ -s "$tmp/chosen" ] || full "nothing chosen"

awk '{ s = $1; $1 = ""; sub(/^ /, "")
	if (!(s in why)) { order[++n] = s; why[s] = $0 }
	else if (index(why[s], $0) == 0) why[s] = why[s] ", " $0 }
	END { for (i = 1; i <= n; i++) print order[i] "\t" why[order[i]] }' \
	"$tmp/chosen" >"$tmp/list"
echo "check-fast: $(wc -l <"$tmp/paths" | tr -d ' ') paths against $base," \
	"$(wc -l <"$tmp/list" | tr -d ' ') of $(wc -l <"$tmp/all" | tr -d ' ') tests" \
	"(map of $(sed -n 's/^# commit //p' "$map" | cut -c1-7))"
if [ -n "$dry" ]; then
	sed 's/^/	/' "$tmp/paths"
	awk -F '\t' '{ printf "  %-44s %s\n", $1, $2 }' "$tmp/list"
	exit 0
fi
exec sh tests/run.sh check $(cut -f1 "$tmp/list")
