# shellcheck shell=sh
# SPDX-License-Identifier: MIT
# gcov_cmd: gcov, or llvm-cov's gcov for a clang build (tools/quality.sh
# coverage, tools/testmap.sh).
gcov_cmd() {
	case $(${CC:-cc} --version 2>/dev/null) in
	*clang*)
		if command -v llvm-cov >/dev/null 2>&1; then
			echo "llvm-cov gcov"
		elif command -v xcrun >/dev/null 2>&1 &&
			xcrun --find llvm-cov >/dev/null 2>&1; then
			echo "xcrun llvm-cov gcov"
		fi
		;;
	*) command -v gcov >/dev/null 2>&1 && echo gcov ;;
	esac
}
