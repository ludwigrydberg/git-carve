#!/bin/sh
# SPDX-License-Identifier: MIT
# The clang-format of the version .clang-format names, as other versions
# format some lines differently: clang-format-<version> or clang-format on
# PATH, or the one pip installs (pip install --user 'clang-format==22.*').
# Prints its path, or else why there is none and exits 1. For pip's it is
# the program in the package and not pip's Python wrapper, which finds the
# package only with the HOME it was installed with (the tests have another).
want=$(sed -n 's/.*formatted with clang-format \([0-9]*\).*/\1/p' .clang-format)
user_bin=$(python3 -m site --user-base 2>/dev/null)/bin
pip_bin=$(python3 -c 'import os, clang_format
print(os.path.join(os.path.dirname(clang_format.__file__), "data", "bin",
		   "clang-format"))' 2>/dev/null)
for c in "clang-format-$want" clang-format "$pip_bin" \
	"$user_bin/clang-format"; do
	p=$(command -v "$c" 2>/dev/null) || continue
	v=$("$p" --version 2>/dev/null | sed -n 's/.*version \([0-9]*\).*/\1/p')
	if [ "$v" = "$want" ]; then
		echo "$p"
		exit 0
	fi
done
echo "no clang-format $want (pip install --user 'clang-format==$want.*')"
exit 1
