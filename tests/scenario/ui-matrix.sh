#!/bin/sh
# SPDX-License-Identifier: MIT
# The UI test matrix (tests/ui/matrix.txt) covers every key that can
# change the repository: each action that src/ui/act_table.c records for
# undo or lets change the repository (undo_op, series_commit_key,
# may_change, changes_repo) has a row, and so has each operation undo_op
# records. Each row names a known action and effect, and a test of make
# check that names the row ("matrix: <id>"). A new changing key without
# a row fails here.
top=$(cd "$(dirname "$0")/../.." && pwd)
. "$(dirname "$0")/../lib.sh"
new_repo
matrix=${UI_MATRIX:-$top/tests/ui/matrix.txt}
table=$top/src/ui/act_table.c
bad=0
gap() {
	echo "ui-matrix: $*"
	bad=1
}

# body <function>...: the lines of these functions of act_table.c
body() {
	awk -v names=" $* " '
		/^[a-z].*[ *][a-z_]+\(/ {
			n = $0
			sub(/\(.*/, "", n)
			sub(/.*[ *]/, "", n)
			on = index(names, " " n " ") > 0
		}
		on { print }
		/^}/ { on = 0 }' "$table"
}
# names <enum prefix> <file>: "ENUM name" for each [ENUM] = { "name"
names() {
	sed -n "s/^[[:space:]]*\[\($1_[A-Z_]*\)\] = { \"\([^\"]*\)\".*/\1 \2/p" "$2"
}
names ACT "$top/src/ui/base/keys.c" >"$tmp/actions"
names OPER "$top/src/shared/optable.c" >"$tmp/opers"
[ -s "$tmp/actions" ] && [ -s "$tmp/opers" ] || fail "no action or operation names"
# name_of <list> <ENUM>...: their names
name_of() {
	_l=$1
	shift
	for _e in "$@"; do
		awk -v e="$_e" '$1 == e { $1 = ""; sub(/^ /, ""); print; f = 1 }
			END { if (!f) print "?" e }' "$_l"
	done
}

acts=$(body series_commit_key undo_op may_change changes_repo |
	grep -o 'ACT_[A-Z_]*' | sort -u)
opers=$(body undo_op | grep -o 'OPER_[A-Z_]*' | grep -v '^OPER_NONE$' | sort -u)
[ -n "$acts" ] && [ -n "$opers" ] || fail "no changing actions found in $table"
# shellcheck disable=SC2086
name_of "$tmp/actions" $acts >"$tmp/want-actions"
# shellcheck disable=SC2086
name_of "$tmp/opers" $opers >"$tmp/want-effects"

grep -v '^#' "$matrix" | grep . >"$tmp/rows"
awk -F ' [|] ' 'NF != 9 { print "a row of " NF " fields, not 9: " $1 }' \
	"$tmp/rows" | while read -r l; do echo "ui-matrix: $l"; done >"$tmp/form"
[ -s "$tmp/form" ] && { cat "$tmp/form"; bad=1; }
cut -d '|' -f1 "$tmp/rows" | tr -d ' ' | sort | uniq -d |
	while read -r id; do echo "ui-matrix: row $id twice"; done >"$tmp/twice"
[ -s "$tmp/twice" ] && { cat "$tmp/twice"; bad=1; }

field() { awk -F ' [|] ' -v n="$1" '{ print $n }' "$tmp/rows"; }
field 2 | sort -u >"$tmp/row-actions"
field 7 | sort -u >"$tmp/row-effects"
while read -r a; do
	grep -qxF "$a" "$tmp/row-actions" ||
		gap "the action $a changes the repository and has no row"
done <"$tmp/want-actions"
while read -r o; do
	grep -qxF "$o" "$tmp/row-effects" ||
		gap "the operation $o has no row"
done <"$tmp/want-effects"
while read -r a; do
	cut -d ' ' -f2- "$tmp/actions" | grep -qxF "$a" ||
		gap "no action $a (git carve keys)"
done <"$tmp/row-actions"
# effects: the operations, the undo entry of take-ours and take-theirs
# (undo.c), a refusal or none
while read -r o; do
	case $o in resolve | refused | -) continue ;; esac
	cut -d ' ' -f2- "$tmp/opers" | grep -qxF "$o" || gap "no operation $o"
done <"$tmp/row-effects"

# it prints only: the flags of the build stay, also when they differ from
# those of the run (make check SANITIZE=1 runs the tests outside make), so
# no make after it rebuilds what the other tests run
flags=$(cat "$top/.build-flags")
make -s -C "$top" print-check-tests CC=no-such-cc | tr ' ' '\n' >"$tmp/check"
[ "$(cat "$top/.build-flags")" = "$flags" ] ||
	fail "print-check-tests changed the build flags"
awk -F ' [|] ' '{ print $1, $9 }' "$tmp/rows" >"$tmp/tests"
while read -r id t; do
	[ -f "$top/$t" ] || { gap "$id: no test $t"; continue; }
	grep -qE "^[a-z]+:$t(@|\$)" "$tmp/check" ||
		gap "$id: $t is not a test of make check"
	grep -qE "# matrix:.* $id( |\$)" "$top/$t" ||
		gap "$id: $t does not name it (# matrix: $id)"
done <"$tmp/tests"
# a test names only rows there are
grep -o '# matrix:.*' "$top"/tests/ui/*.sh | sed 's/.*# matrix://' |
	tr ' ' '\n' | grep . | sort -u | while read -r id; do
		cut -d '|' -f1 "$tmp/rows" | tr -d ' ' | grep -qxF "$id" ||
			echo "ui-matrix: a test names $id, which is no row"
	done >"$tmp/stray"
[ -s "$tmp/stray" ] && { cat "$tmp/stray"; bad=1; }

[ $bad -eq 0 ] || fail "the UI test matrix is incomplete (tests/ui/matrix.txt)"
exit 0
