#!/bin/sh
# SPDX-License-Identifier: MIT
# Code quality checks, run by make lint, analyze, coverage, fuzz-long and
# sizes, where make check runs lint and analyze. Each part needs its tool, and one
# that is missing prints SKIP while the others still run. POSIX sh.
set -u
top=$(cd "$(dirname "$0")/.." && pwd)
cd "$top" || exit 1
CC=${CC:-cc}
# the C files of every folder of src
SRC_C=$(find src -name '*.c' | sort)
SOURCES="$SRC_C $(find src -name '*.h' | sort)
$(ls tests/unit/*.c tests/unit/*.h tests/fuzz/*.c tests/fuzz/*.h)"
SHELL_FILES=$(ls tests/*.sh tests/*/*.sh tools/*.sh)
# tools installed with pip install --user (lizard, clang-tidy)
user_bin=$(python3 -m site --user-base 2>/dev/null)/bin
PATH=$PATH:$user_bin
export PATH
# The limits of a function (lizard's cyclomatic complexity, parameters and
# lines of code) and of a module (lines of code as cloc counts them).
# tools/*.allow know the functions and modules above them as they are, and
# none may grow (ratchet).
CCN_MAX=40
PARAMS_MAX=7
NLOC_MAX=100
MODULE_MAX=600

have() {
	command -v "$1" >/dev/null 2>&1
}

# missing <tool> <why>: a tool that is not there fails the check, unless
# the run names it in CARVE_SKIP_TOOLS (clang-format shellcheck codespell
# lizard cloc clang-tidy cppcheck gcc-analyzer gcov), so that no check
# goes away unnoticed.
missing() {
	case " ${CARVE_SKIP_TOOLS:-} " in
	*" $1 "*)
		echo "SKIP $1: $2"
		return 0
		;;
	esac
	echo "quality: $1: $2 (install it, or name it in CARVE_SKIP_TOOLS)"
	return 1
}

ncurses_cflags() {
	pkg-config --cflags ncursesw 2>/dev/null ||
		pkg-config --cflags ncurses 2>/dev/null
}

# The flags the sources build with, for the tools that parse them.
cflags() {
	f="-std=gnu11 $(ncurses_cflags) -DCARVE_VERSION=\"x\" -Isrc"
	case $(uname) in Darwin) f="$f -D_DARWIN_C_SOURCE" ;; esac
	if have xcrun; then
		f="$f -isysroot $(xcrun --show-sdk-path)"
	fi
	echo "$f"
}

lint_format() {
	cf=$(sh tools/clang-format.sh) || {
		missing clang-format "$cf"
		return
	}
	rc=0
	for f in $SOURCES; do
		if ! "$cf" --dry-run --Werror "$f" >/dev/null 2>&1; then
			echo "lint: $f is not formatted (make format)"
			rc=1
		fi
	done
	return $rc
}

lint_shell() {
	have shellcheck || {
		missing shellcheck "not installed"
		return
	}
	# SC1091, the libraries are sourced by path. SC2154, their
	# variables. SC2034, variables the libraries read. SC2015, "a && b
	# || c" on purpose. SC2016, single quotes keep $ for the shell run
	# later. SC1083, a literal { in tmux key names.
	# shellcheck disable=SC2086
	shellcheck -x -P tests -f gcc \
		-e SC1091,SC2154,SC2034,SC2015,SC2016,SC1083 $SHELL_FILES
}

lint_spelling() {
	have codespell || {
		missing codespell "not installed"
		return
	}
	codespell src tests docs tools README.md CONTRIBUTING.md Makefile
}

# ratchet <what> <max> <allow file> <measures>: whatever the measures
# ("name number" lines) have above max must be in the allow file with its
# number. More fails, and less too, so that the number follows it down. A
# known one within the limit again must leave the file.
ratchet() {
	awk -v what="$1" -v max="$2" -v allow="$3" '
	NR == FNR {
		if ($0 !~ /^#/ && NF == 2)
			known[$1] = $2
		next
	}
	$2 > max + 0 {
		over[$1] = 1
		if (!($1 in known)) {
			printf "lint: %s has %s %d, at most %d\n", $1, what,
				$2, max
			bad = 1
		} else if ($2 > known[$1] + 0) {
			printf "lint: %s has %s %d, more than the %d of %s:" \
				" make it smaller, or raise that number in a" \
				" commit that says why\n", $1, what, $2,
				known[$1], allow
			bad = 1
		} else if ($2 < known[$1] + 0) {
			printf "lint: %s has %s %d now: lower it in %s\n", $1,
				what, $2, allow
			bad = 1
		}
	}
	END {
		for (k in known)
			if (!(k in over)) {
				printf "lint: %s is within the %s limit now:" \
					" drop it from %s\n", k, what, allow
				bad = 1
			}
		exit bad
	}' "$3" "$4"
}

# The functions' complexity, parameters and length, the modules' size and
# the blocks of code that are the same in several places, each against
# its limit and tools/*.allow.
lint_measures() {
	have lizard || {
		missing lizard "not installed (pip install --user lizard)"
		return
	}
	have cloc || {
		missing cloc "not installed"
		return
	}
	lizard --csv src 2>/dev/null >"$tmp/fn.csv"
	awk -F, '{ gsub(/"/, ""); print $7 ":" $8, $2 }' "$tmp/fn.csv" >"$tmp/ccn"
	awk -F, '{ gsub(/"/, ""); print $7 ":" $8, $4 }' "$tmp/fn.csv" >"$tmp/par"
	awk -F, '{ gsub(/"/, ""); print $7 ":" $8, $1 }' "$tmp/fn.csv" >"$tmp/nloc"
	cloc --quiet --by-file --csv --include-ext=c src |
		awk -F, '$2 ~ /^src\// { print $2, $5 }' >"$tmp/size"
	# the number of duplicate blocks each file has a part of. The order of
	# the files changes what lizard finds, and so it is the same everywhere.
	# shellcheck disable=SC2046
	lizard -Eduplicate $(find src -name '*.[ch]' | LC_ALL=C sort) \
		2>/dev/null |
		awk '/^Duplicate block/ { split("", seen); next }
		/^src\/.*:[0-9]+ ~ [0-9]+$/ {
			f = $1
			sub(/:[0-9]+$/, "", f)
			if (!(f in seen)) {
				seen[f] = 1
				n[f]++
			}
		}
		END { for (f in n) print f, n[f] }' >"$tmp/dup"
	rc=0
	ratchet complexity "$CCN_MAX" tools/complexity.allow "$tmp/ccn" || rc=1
	ratchet parameters "$PARAMS_MAX" tools/params.allow "$tmp/par" || rc=1
	ratchet "lines of code" "$NLOC_MAX" tools/length.allow "$tmp/nloc" ||
		rc=1
	ratchet "lines of code" "$MODULE_MAX" tools/sizes.allow "$tmp/size" ||
		rc=1
	ratchet "duplicate blocks" 0 tools/duplicates.allow "$tmp/dup" || rc=1
	return $rc
}

lint() {
	tmp=$(mktemp -d) || exit 1
	bad=0
	lint_format || bad=1
	# kernel comments, reverse xmas tree
	# shellcheck disable=SC2086
	perl tools/style.pl $SOURCES || bad=1
	lint_shell || bad=1
	lint_spelling || bad=1
	lint_measures || bad=1
	rm -rf "$tmp"
	[ $bad = 0 ] && echo "lint: ok"
	return $bad
}

# each_file <what>: tools/quality.sh <what> <file> for every source file,
# as many at a time as there are CPUs, the outputs as they end
each_file() {
	# shellcheck disable=SC2086
	printf '%s\n' $SRC_C |
		xargs -n 1 -P "$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)" \
			sh "$0" "$1"
}

# One file each, for each_file.
tidy_one() {
	# shellcheck disable=SC2046
	clang-tidy --quiet "$1" -- $(cflags) 2>/dev/null
}
clang_one() {
	# shellcheck disable=SC2046
	clang --analyze $(cflags) -Xanalyzer \
		-analyzer-disable-checker=security.insecureAPI.DeprecatedOrUnsafeBufferHandling \
		-o /dev/null "$1" 2>&1
}
gcc_one() {
	# shellcheck disable=SC2046,SC2086
	LC_ALL=C $GCC_ANALYZER -std=gnu11 -fanalyzer $GCC_ANALYZER_FLAGS \
		-O1 -Wall -Wextra \
		-Wno-unused-parameter $(ncurses_cflags) -DCARVE_VERSION='"x"' \
		-Isrc -c "$1" -o /dev/null 2>&1
}

# clang-tidy with .clang-tidy (its clang-analyzer checks are clang's
# static analyzer), else clang --analyze alone.
analyze_clang() {
	if have clang-tidy; then
		each_file tidy-one | grep -E ': (error|warning):' && return 1
		return 0
	fi
	missing clang-tidy "not installed (pip install --user clang-tidy)" ||
		return 1
	have clang || return 0
	echo "analyze: clang --analyze instead"
	out=$(mktemp) || exit 1
	each_file clang-one | grep 'warning:' >"$out"
	rc=0
	[ -s "$out" ] && { sed 's/^/analyze: /' "$out"; rc=1; }
	rm -f "$out"
	return $rc
}

# A gcc with -fanalyzer: CC, else gcc or gcc-<version> on PATH.
analyzer_gcc() {
	for c in "$CC" gcc $(seq 20 -1 10 | sed 's/^/gcc-/'); do
		have "$c" || continue
		if "$c" -fanalyzer -x c -c /dev/null -o /dev/null 2>/dev/null; then
			echo "$c"
			return 0
		fi
	done
	return 1
}

analyze_gcc() {
	GCC_ANALYZER=$(analyzer_gcc) || {
		missing gcc-analyzer "no gcc with -fanalyzer (a gcc of version 10 or newer)"
		return
	}
	# gcc 16 takes two free(NULL) of different variables for a double
	# free. gcc 13 and 15 (CI and tests/linux) still check it.
	GCC_ANALYZER_FLAGS=
	[ "$("$GCC_ANALYZER" -dumpversion | cut -d. -f1)" -ge 16 ] &&
		GCC_ANALYZER_FLAGS=-Wno-analyzer-double-free
	export GCC_ANALYZER GCC_ANALYZER_FLAGS
	out=$(mktemp) || exit 1
	each_file gcc-one | grep 'warning:' >"$out"
	# drop the checked findings of tools/analyzer.supp (LC_ALL=C above
	# quotes names as they are written there)
	awk 'BEGIN { n = 0 }
	NR == FNR {
		if ($0 ~ /^#/ || $0 == "") next
		file[n] = substr($0, 1, index($0, ": ") - 1)
		text[n] = substr($0, index($0, ": ") + 2)
		n++
		next
	}
	{
		for (i = 0; i < n; i++)
			if (index($0, file[i] ":") == 1 && index($0, text[i]))
				next
		print
	}' tools/analyzer.supp "$out" >"$out.left"
	rc=0
	[ -s "$out.left" ] && { sed 's/^/analyze: /' "$out.left"; rc=1; }
	rm -f "$out" "$out.left"
	return $rc
}

analyze() {
	bad=0
	analyze_clang || bad=1
	# varFuncNullUB: the git_* argument lists end in NULL, which the
	# sentinel attribute in git.h checks at compile time.
	# normalCheckLevelMaxBranches is a note that cppcheck 2.17 counts as
	# an error.
	if have cppcheck; then
		cppcheck --quiet --error-exitcode=1 --inline-suppr \
			--enable=warning,portability,performance \
			--suppress=varFuncNullUB \
			--suppress=normalCheckLevelMaxBranches \
			--std=c11 -Isrc src || bad=1
	else
		missing cppcheck "not installed" || bad=1
	fi
	analyze_gcc || bad=1
	[ $bad = 0 ] && echo "analyze: ok"
	return $bad
}

# gcov, or llvm-cov's gcov for a clang build.
gcov_cmd() {
	case $($CC --version 2>/dev/null) in
	*clang*)
		if have llvm-cov; then
			echo "llvm-cov gcov"
		elif have xcrun && xcrun --find llvm-cov >/dev/null 2>&1; then
			echo "xcrun llvm-cov gcov"
		fi
		;;
	*) have gcov && echo gcov ;;
	esac
}

# The lines and branches taken of each file so far, in summary.txt and
# branches.txt of $dir, and their totals after the stage $1 in stages.txt.
# The counts of gcov add up from stage to stage.
coverage_count() {
	: >"$dir/branches.txt"
	# shellcheck disable=SC2086
	(cd "$dir.build" &&
	 for f in $SRC_C; do
		$gc -b -o "$(dirname "$f")" "$f" 2>/dev/null |
			awk -v f="$f" -v br="$dir/branches.txt" '
			/^Lines executed:/ && !l {
				sub(/^Lines executed:/, ""); print f ": " $0; l = 1 }
			/^Taken at least once:/ && !b {
				sub(/^Taken at least once:/, "")
				print f ": " $0 >>br; b = 1 }'
	 done) >"$dir/summary.txt"
	{
		coverage_total lines "$dir/summary.txt"
		coverage_total branches "$dir/branches.txt"
	} | tr '\n' ' ' | awk -v s="$1" '{ printf "coverage: %-10s %s %s, %s %s\n",
		"+" s, $1, $2, $3, $4 }' >>"$dir/stages.txt"
}

# "<percent>% <what>" of a file of "<file>: <percent>% of <n>" lines
coverage_total() {
	awk -v w="$1" '{ p = $2; sub(/%/, "", p); n = $4
		covered += p * n / 100; total += n }
	END { if (total) printf "%.1f%% %s\n", 100 * covered / total, w }' "$2"
}

# Line coverage of all of make check, built apart in coverage/, with the
# total after each stage: the unit tests, then the scenario tests that
# run the binaries, fuzz, the TUI in tmux and perf (docs/ROBUSTNESS.md).
# Under COVERAGE_MIN percent, if that is set, it fails.
coverage() {
	gc=$(gcov_cmd)
	[ -n "$gc" ] || {
		missing gcov "no gcov or llvm-cov"
		return
	}
	dir=$top/coverage
	rm -rf "$dir.build" "$dir"
	mkdir -p "$dir.build" "$dir" || exit 1
	: >"$dir/stages.txt"
	git ls-files -z | xargs -0 tar cf - | (cd "$dir.build" && tar xf -)
	# every stage, whatever an earlier one did
	for stage in unit scenario fuzz ui perf; do
		(cd "$dir.build" && make -s COVERAGE=1 CFLAGS='-O0 -g' \
			"check-$stage") ||
			echo "coverage: the $stage tests failed; counted anyway"
		coverage_count "$stage"
	done
	mv "$dir.build"/*.gcov "$dir/" 2>/dev/null
	rm -rf "$dir.build"
	cat "$dir/summary.txt"
	{
		printf 'coverage: %s of ' "$(coverage_total lines \
			"$dir/summary.txt" | cut -d' ' -f1)"
		awk '{ n += $4 } END { print n " lines" }' "$dir/summary.txt"
		printf 'coverage: %s of ' "$(coverage_total branches \
			"$dir/branches.txt" | cut -d' ' -f1)"
		awk '{ n += $4 } END { print n " branches taken" }' \
			"$dir/branches.txt"
	} | tee "$dir/total.txt"
	cat "$dir/stages.txt"
	awk -v min="${COVERAGE_MIN:-0}" 'NR == 1 { p = $2; sub(/%/, "", p)
		if (p + 0 < min + 0) { print "coverage: under " min "%"; exit 1 } }' \
		"$dir/total.txt" || return 1
	coverage_ratchet "$dir"
}

# The lines covered of each file, whole percent, against
# tools/coverage.allow: none may fall, and a rise is written down there.
# The numbers are those of macOS with its git, where the code paths of
# the newest git features run. Elsewhere they differ and are not held.
# COVERAGE_SAVE=1 writes the file.
coverage_ratchet() {
	allow=tools/coverage.allow
	awk '{ f = $1; sub(/:$/, "", f); p = $2; sub(/%/, "", p)
		printf "%s %d\n", f, p }' "$1/summary.txt" | sort >"$1/files.txt"
	if [ -n "${COVERAGE_SAVE:-}" ]; then
		{
			echo "# the lines of each file the tests cover, whole" \
				"percent, on macOS (make coverage)"
			cat "$1/files.txt"
		} >"$allow"
		echo "coverage: wrote $allow"
		return 0
	fi
	[ "$(uname)" = Darwin ] || {
		echo "coverage: $allow holds the numbers of macOS: not checked here"
		return 0
	}
	awk -v allow="$allow" '
	NR == FNR { if ($0 !~ /^#/ && NF == 2) want[$1] = $2; next }
	{ seen[$1] = 1
	  if (!($1 in want)) {
		printf "coverage: %s is not in %s: add it (COVERAGE_SAVE=1)\n",
			$1, allow; bad = 1
	  } else if ($2 < want[$1]) {
		printf "coverage: %s covers %d%% of its lines, less than the" \
			" %d%% of %s: test it, or lower that number in a" \
			" commit that says why\n", $1, $2, want[$1], allow
		bad = 1
	  } else if ($2 > want[$1]) {
		printf "coverage: %s covers %d%% now: raise it in %s\n", $1,
			$2, allow; bad = 1
	  } }
	END { for (f in want) if (!(f in seen)) {
		printf "coverage: %s has no file now: drop it from %s\n", f,
			allow; bad = 1 }
	      exit bad }' "$allow" "$1/files.txt"
}

fuzz_long() {
	make -s git-carve tests/fuzz/fuzz || exit 1
	iters=${FUZZ_ITERS:-20000}
	for seed in ${FUZZ_SEEDS:-1 2 3 4 5}; do
		echo "fuzz-long: seed $seed, $iters iterations"
		FUZZ_SEED=$seed FUZZ_ITERS=$iters sh tests/run.sh fuzz \
			tests/fuzz/*.sh || exit 1
	done
}

# The lines of code of every module, biggest first, without blank lines and
# comments as cloc counts them.
sizes() {
	have cloc || {
		missing cloc "not installed"
		return
	}
	cloc --quiet --by-file --csv --include-ext=c src |
		awk -F, '$2 ~ /^src\// { printf "%6d  %s\n", $5, $2 }' | sort -rn
}

case ${1:-} in
tidy-one) tidy_one "$2" ;;
clang-one) clang_one "$2" ;;
gcc-one) gcc_one "$2" ;;
lint) lint ;;
analyze) analyze ;;
coverage) coverage ;;
fuzz-long) fuzz_long ;;
sizes) sizes ;;
*) echo "usage: tools/quality.sh lint|analyze|coverage|fuzz-long|sizes" >&2
   exit 2 ;;
esac
