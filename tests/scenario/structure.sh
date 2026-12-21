#!/bin/sh
# SPDX-License-Identifier: MIT
# The rules for new code (CONTRIBUTING.md) that a script can check, on the
# built objects and the sources. An allow-list holds what is known and
# still to be fixed, and it may only shrink. The lists of files are split
# into words on purpose.
# shellcheck disable=SC2086
. "$(dirname "$0")/../lib.sh"
top=$(cd "$TESTS_DIR/.." && pwd)
new_repo	# $tmp
cd "$top" || fail "cd $top"
ls src/base/git.o src/ui/ui.o >/dev/null 2>&1 || fail "build first: no objects"
# the sources and objects of every folder of src, the core's apart. An
# object whose source is gone (moved or removed) is left from an older build.
c_files=$(find src -name '*.c' | sort)
h_files=$(find src -name '*.h' | sort)
objs=$(for o in $(find src -name '*.o' | sort); do
	[ -f "${o%.o}.c" ] && echo "$o"
done)
core_objs=$(echo "$objs" | grep -v -e '^src/ui/' -e '^src/cli/' -e '^src/serve/')
bad=0
problem() {
	echo "structure: $*" >&2
	bad=1
}

# --- the layers are the folders of src. base (util below the rest) <
# read < change < shared (what operations share) < ops, then the TUI's own
# base < view < draw < actions < its loop at the top of ui. A module uses
# its own layer or lower ones, and the modules do not use each other in a
# cycle. The CLI and the server for editors are the other frontends, above
# the core, and no frontend uses another.
rank() {
	case $1 in
	base/util) echo 0 ;;
	base/*) echo 1 ;;
	read/*) echo 2 ;;
	change/*) echo 3 ;;
	shared/*) echo 4 ;;
	ops/*) echo 5 ;;
	serve/*) echo 8 ;;
	cli/*) echo 9 ;;
	ui/base/*) echo 10 ;;
	ui/view/*) echo 11 ;;
	ui/draw/*) echo 12 ;;
	ui/actions/*) echo 13 ;;
	ui/*/*) echo none ;;
	ui/*) echo 14 ;;
	*) echo none ;;
	esac
}
for o in $objs; do
	m=$(echo "$o" | sed 's,^src/,,; s,\.o$,,')
	[ "$(rank "$m")" = none ] &&
		problem "src/$m.c is in no layer (a folder of CONTRIBUTING.md)"
done
# edges still to remove, none now, and an entry needs a reason
allowed_edges=''
for o in $objs; do
	m=$(echo "$o" | sed 's,^src/,,; s,\.o$,,')
	nm -g "$o" | awk -v m="$m" '$2 ~ /^[TDBSC]$/ {
		s = $3; sub(/^_/, "", s); print "D", m, s }'
	nm -u "$o" | awk -v m="$m" '{ s = $NF; sub(/^_/, "", s); print "U", m, s }'
done | awk '$1 == "D" { def[$3] = $2; next } { use[++n] = $2 " " $3 }
	END { for (i = 1; i <= n; i++) { split(use[i], a, " ")
		if ((a[2] in def) && def[a[2]] != a[1]) e[a[1] " " def[a[2]]] = 1 }
		for (k in e) print k }' | sort >"$tmp/edges"
[ "$(wc -l <"$tmp/edges")" -gt 30 ] || fail "too few edges: $(cat "$tmp/edges")"
frontend() {
	case $1 in ui/*) echo ui ;; cli/*) echo cli ;; serve/*) echo serve ;; esac
}
while read -r from to; do
	ff=$(frontend "$from") ft=$(frontend "$to")
	[ -n "$ff" ] && [ -n "$ft" ] && [ "$ff" != "$ft" ] &&
		problem "$from uses $to, a module of another frontend"
	rf=$(rank "$from")
	[ "$rf" = 9 ] && continue
	if [ "$(rank "$to")" -gt "$rf" ]; then
		echo "$allowed_edges" | grep -qx "$from $to" ||
			problem "$from uses $to, a higher layer"
	fi
done <"$tmp/edges"
[ -n "$allowed_edges" ] && echo "$allowed_edges" | while read -r from to; do
	grep -qx "$from $to" "$tmp/edges" ||
		echo "structure: $from no longer uses $to: drop it from" \
			"allowed_edges" >&2
done
# tsort reports longer cycles
grep -vxF "$allowed_edges" "$tmp/edges" | tsort >/dev/null 2>"$tmp/tsort"
[ -s "$tmp/tsort" ] && problem "a cycle between modules: $(cat "$tmp/tsort")"

# --- only spawn.c starts processes
grep -nE '(^|[^a-z_.>])(posix_spawnp?|fork|vfork|execv[pe]*|execl[pe]*|popen|system) *\(' \
	$c_files | grep -v '^src/base/spawn\.c:' >"$tmp/spawn" &&
	problem "a process started outside spawn.c: $(cat "$tmp/spawn")"

# --- the frontends ask the core, not git. The exceptions are the two
# background runs, the untracked scan and the diff cache, which start git
# with arguments the core builds and read it while keys come.
allowed_git='src/ui/view/dcache.c 1
src/ui/view/scan.c 1'
for f in $(find src/ui src/cli src/serve -name '*.c' | sort); do
	n=$(grep -cE '(^|[^a-z_])(git_out|git_quiet|git_line|git_status_of|git_env|git_in|run_git|bg_start)\(' "$f")
	max=$(echo "$allowed_git" | awk -v f="$f" '$1 == f { print $2 }')
	[ "$n" -le "${max:-0}" ] ||
		problem "$f runs git $n times itself (allowed ${max:-0})"
done

# --- no mutable state in the core (zero-initialized data)
for o in $core_objs; do
	# (the counters of a coverage build and the markers of the address
	# sanitizer are not the code's)
	nm "$o" | awk '$2 ~ /^[BbCc]$/ { print $3 }' |
		grep -v -e '^ltmp' -e gcov -e '__llvm' -e '__profc' \
			-e '_asan[._]' |
		sed "s,^,$o: ," >>"$tmp/globals"
done
[ -s "$tmp/globals" ] && problem "mutable state in the core: $(cat "$tmp/globals")"

# --- options that make git's output parseable are in git.h only
grep -n 'core\.quotePath' $c_files $h_files |
	grep -v '^src/base/git\.h:' >"$tmp/plain" &&
	problem "use GIT_PLAIN: $(cat "$tmp/plain")"

# --- one name, one helper, no static function name in two files
for f in $c_files; do
	sed -n 's/^static [^(=]*[ *]\([a-z_][a-z0-9_]*\)(.*/\1/p' "$f" | sort -u
done | sort | uniq -d >"$tmp/statics"
[ -s "$tmp/statics" ] && problem "static functions of the same name in" \
	"two files (share one, or name them apart): $(cat "$tmp/statics")"

# --- test helpers live in the libraries
grep -h -o '^[a-z_]*()' tests/*.sh tests/*/*.sh | sort | uniq -d \
	>"$tmp/helpers"
[ -s "$tmp/helpers" ] && problem "a test helper defined twice (move it to" \
	"tests/lib.sh): $(cat "$tmp/helpers")"

# --- one text, one place. A string of 25 characters or more written twice
# is a #define, though git arguments that read the same are fine.
cat $c_files | grep -ohE '"[^"]{25,}"' | sort | uniq -d |
	grep -vF -e '"--decorate-refs=' -e ') && saved && ' >"$tmp/dups"
[ -s "$tmp/dups" ] && problem "the same text twice (make it a #define):" \
	"$(cat "$tmp/dups")"

# --- a global function has a user outside its file (or a unit test)
cat tests/unit/*.c tests/fuzz/*.c | grep -oE '[a-z_][a-z0-9_]*\(' |
	tr -d '(' | sort -u >"$tmp/testuses"
for o in $objs; do
	m=$(echo "$o" | sed 's,^src/,,; s,\.o$,,')
	nm -g "$o" | awk -v m="$m" '$2 == "T" { s = $3; sub(/^_/, "", s)
		print "D", m, s }'
	nm -u "$o" | awk -v m="$m" '{ s = $NF; sub(/^_/, "", s); print "U", m, s }'
done | awk 'NR == FNR { t[$1] = 1; next }
	$1 == "D" { def[$3] = $2; next } { if (!(($3) in used)) used[$3] = ""
		used[$3] = used[$3] " " $2 }
	END { for (s in def) { u = used[s]; gsub(" " def[s] "( |$)", " ", u)
		if (u !~ /[a-z]/ && !(s in t) && s != "main")
			print def[s] ": " s } }' "$tmp/testuses" - |
	sort >"$tmp/unused"
[ -s "$tmp/unused" ] && problem "global but used only in its own file" \
	"(make it static) or nowhere: $(cat "$tmp/unused")"

# --- functions stay small, at most 150 lines, except the diff parser, a
# state machine with golden tests
allowed_long='diff_parse'
for f in $c_files; do
	awk -v F="$f" '
	/^[A-Za-z_].*\(/ && !/;[ \t]*$/ { sig = $0 }
	/^\{/ { if (sig != "") { start = NR; name = sig; infn = 1 } next }
	infn && /^\}/ { n = split(name, p, "("); k = split(p[1], q, /[ \t*]+/)
		if (NR - start - 1 > 150) print q[k], NR - start - 1, F
		infn = 0; sig = "" }' "$f"
done >"$tmp/long"
while read -r name lines file; do
	echo "$allowed_long" | grep -qx "$name" ||
		problem "$file: $name has $lines lines (at most 150)"
done <"$tmp/long"

# --- every key action does something, through a function in action_fn
# (src/ui/act_table.c), except quit, which handle_key answers itself
grep -o 'ACT_[A-Z_]*' src/ui/base/keys.h | sort -u >"$tmp/acts"
awk '/action_fn\[NACTIONS\]/,/^};/' src/ui/act_table.c | grep -o 'ACT_[A-Z_]*' |
	sort -u >"$tmp/tbl"
comm -23 "$tmp/acts" "$tmp/tbl" | grep -vx 'ACT_NONE\|ACT_PREFIX\|ACT_QUIT' \
	>"$tmp/noact" && problem "actions without a function in action_fn:" \
	"$(cat "$tmp/noact")"

# --- every operation of src/shared/optable.c has a CLI command of its name
# (commit --amend is commit with an option), a scenario test that runs it,
# and the paths undo saves when it changes the work tree. A command that
# names an operation has its name.
sed -n 's/^.*\[\(OPER_[A-Z_]*\)\] = { "\([^"]*\)", \(UNDO_[A-Z]*\),.*/\1 \3 \2/p' \
	src/shared/optable.c | grep -v '^OPER_NONE ' >"$tmp/ops"
[ "$(wc -l <"$tmp/ops")" -gt 20 ] || fail "too few operations: $(cat "$tmp/ops")"
sed -n 's/^[[:space:]]*{ "\([a-z-]*\)", cmd_[a-z_]*, \([^,]*\), \(OPER_[A-Z_]*\) },$/\1 \2 \3/p' \
	src/cli/cli.c >"$tmp/cmds"
[ "$(wc -l <"$tmp/cmds")" -gt 20 ] ||
	fail "too few CLI commands read from src/cli/cli.c: $(cat "$tmp/cmds")"
while read -r id undo name; do
	cmd=${name%% *}
	grep -q "^$cmd " "$tmp/cmds" ||
		problem "operation $name has no CLI command"
	grep -qE "(^|[^a-z_])carve $cmd( |\$)" tests/scenario/*.sh ||
		problem "no scenario test runs the operation $name"
	[ "$cmd" = "$name" ] || continue
	files=$(awk -v c="$cmd" '$1 == c { print $2 }' "$tmp/cmds")
	if [ "$undo" = UNDO_WORKTREE ] && [ "$files" = 0 ]; then
		problem "$name changes the work tree but its CLI entry names no paths"
	fi
	awk -v c="$cmd" -v i="$id" '$1 == c && $3 != i { exit 1 }' "$tmp/cmds" ||
		problem "the CLI command $cmd names another operation than $id"
done <"$tmp/ops"

# --- refusals read "reason; what to do", with one "; " at most, no full
# stop, and lower case, though a name such as HEAD may start it
perl -e 'undef $/;
for my $f (@ARGV) {
	open my $h, "<", $f or die; my $s = <$h>;
	while ($s =~ /\b(?:repo_err\(\s*[a-z.>-]+,|set_msg\(true,)\s*((?:"(?:[^"\\]|\\.)*"\s*)+)/g) {
		my $lit = $1; my $line = 1 + (substr($s, 0, $-[0]) =~ tr/\n//);
		my $t = join "", ($lit =~ /"((?:[^"\\]|\\.)*)"/g);
		my @semi = ($t =~ /; /g);
		print "$f:$line: two \"; \": $t\n" if @semi > 1;
		print "$f:$line: a full stop: $t\n" if $t =~ /\.$/;
		print "$f:$line: upper case: $t\n" if $t =~ /^[A-Z][a-z]/;
	}
}' $c_files >"$tmp/refusals"
[ -s "$tmp/refusals" ] && problem "refusal texts: $(cat "$tmp/refusals")"

# --- dropped features are gone from the code and the user documentation
# (gc.c cleans up what they left in repositories)
grep -rnI -iE 'carve review|carve check|checkCmd|checkDir|REVIEW [0-9]' \
	src tests README.md CONTRIBUTING.md docs/*.1 \
	docs/KPI.md 2>/dev/null |
	grep -v -e '^src/ops/gc\.c:' -e '^tests/scenario/gc' \
		-e '^tests/scenario/cleanup\.sh:' \
		-e '^tests/scenario/structure\.sh:' >"$tmp/dropped" &&
	problem "a dropped feature is still named: $(cat "$tmp/dropped")"

# --- the questions and the help have one source in the core, ops/ask.h
# and ops/help.c, for every frontend. The TUI asks only those (confirm()
# with an ASK_ text, or ask_yes() in actions/confirm.c). The Vim plugin asks only
# what git-carve-serve asks (Answered), its key table has no descriptions
# and it has no help sections of its own. Allowed: Absorb, which asks
# over its plan as the TUI shows its plan as a list, and
# SquashIntoTarget, which asks the server's question before its choice
# of the message.
grep -rn 'confirm(' src --include=*.c | grep -v -e '^src/ui/actions/confirm\.c:' \
	-e 'confirm(ASK_' >"$tmp/asks" &&
	problem "a question not from ops/ask.h: $(cat "$tmp/asks")"
awk '/^(export )?def / { fn = $0; sub(/^(export )?def /, "", fn)
	sub(/\(.*/, "", fn) }
/confirm\(/ && FILENAME !~ /edit\.vim$/ { print FILENAME ":" FNR ": " $0 }
/edit\.Ask\(/ && fn != "Answered" && fn != "Absorb" &&
	fn != "SquashIntoTarget" {
	print FILENAME ":" FNR ": " $0 }' vim/autoload/carve/*.vim >"$tmp/vasks"
[ -s "$tmp/vasks" ] &&
	problem "the plugin asks a question of its own: $(cat "$tmp/vasks")"
awk '/^const TABLE = \[/ { on = 1; next } on && /^\]/ { on = 0 }
on && !/(\x27\x27|\)\x27)\],$/ { print FNR ": " $0 }
/^const SECTIONS/ { print FNR ": " $0 }' vim/autoload/carve/keys.vim >"$tmp/vhelp"
[ -s "$tmp/vhelp" ] &&
	problem "help text of the plugin's own in keys.vim: $(cat "$tmp/vhelp")"

# Numbers from outside go through the strict parsers (parse_int,
# parse_long, repo_config_range), which refuse signs, spaces and
# overflow. These read git's output or git carve's own files
# (indexfile.c the hex flags of ls-files --debug, for git before 2.28).
raw_ok='src/base/util.c
src/base/indexfile.c
src/base/config.c
src/base/carvelock.c
src/base/testpoint.c
src/read/diffscan.c
src/shared/message.c
src/ops/gc.c
src/ops/undo.c
src/ops/undo_entry.c
src/ops/move.c'
find src -name '*.c' -exec grep -nE '\<(strto[a-z]*|ato[il]l?|sscanf)\(' {} + |
	grep -vF "$(echo "$raw_ok" | sed 's/$/:/')" >"$tmp/raw"
[ -s "$tmp/raw" ] &&
	problem "a number read without parse_int, parse_long or repo_config_range: $(cat "$tmp/raw")"
for f in $raw_ok; do
	grep -qE '\<(strto[a-z]*|ato[il]l?|sscanf)\(' "$f" ||
		echo "structure: $f reads no number itself now: drop it from raw_ok" >&2
done

# Every command of the CLI is run interrupted at each git (lib-ops.sh), or
# reads only (the list here), or tools/interrupt.allow says why not (rule
# 24). A new command so always needs a decision.
read_only='blame
diff
place
prefix
renames
show
status
trailer-people
version'
awk '/^	\{ "[a-z-]+", cmd_/ { sub(/^	\{ "/, ""); sub(/".*/, ""); print }' 	src/cli/cli.c | sort -u >"$tmp/commands"
sed -n 's/.*_c="carve \([a-z-]*\).*/\1/p' tests/lib-ops.sh |
	sort -u >"$tmp/interrupted"
sed -e '/^#/d' -e 's/ .*//' tools/interrupt.allow | sort -u >"$tmp/excused"
echo "$read_only" | sort -u >"$tmp/reading"
sort -u "$tmp/interrupted" "$tmp/excused" "$tmp/reading" >"$tmp/known"
comm -23 "$tmp/commands" "$tmp/known" >"$tmp/unknown"
[ -s "$tmp/unknown" ] &&
	problem "commands not run interrupted (tests/lib-ops.sh), not read-only and not in tools/interrupt.allow: $(tr '\n' ' ' <"$tmp/unknown")"
# and no list names what another has, or a command that is gone
sort "$tmp/interrupted" "$tmp/excused" "$tmp/reading" | uniq -d >"$tmp/stale"
comm -13 "$tmp/commands" "$tmp/known" >>"$tmp/stale"
[ -s "$tmp/stale" ] &&
	problem "commands in two lists or gone (lib-ops.sh, tools/interrupt.allow, read_only): $(tr '\n' ' ' <"$tmp/stale")"

[ "$bad" = 0 ] || fail "structure rules broken (CONTRIBUTING.md)"
exit 0
