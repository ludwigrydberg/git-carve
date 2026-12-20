#!/bin/sh
# SPDX-License-Identifier: MIT
# make torture: every test of make check with 25 times the fuzzing and
# every crash point, every test again without the features of a newer
# git, the TUI tests TORTURE_REPEAT times more to find the
# flaky ones, all of it again under AddressSanitizer and UBSan, the KPIs
# against their baselines (make kpi, and on the Linux checkout in
# ACTIONS_KERNEL make kpi-actions and make kpi on its v7.1 to v7.2), and
# every commit since the last tag built
# (tests/check-commits.sh). TORTURE_STEPS names the steps to run, all of
# them by default (tests nocaps ui sanitize kpi commits), so that CI runs
# them on runners of their own. Each step gives its time.
# usage: tests/torture.sh <tests of make check>
top=$(cd "$(dirname "$0")/.." && pwd)
cd "$top" || exit 1
bad=
jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)
# Only the KPI step times the kernel. The tests run under load and the
# sanitizers, and actions.sh would hold their times to the baselines.
kernel=$ACTIONS_KERNEL
unset ACTIONS_KERNEL
# the long fuzz and every crash point take longer than make check's,
# which gives each test an hour (crash.sh up to 30 min on a loaded Mac)
CARVE_TEST_TIMEOUT=${CARVE_TEST_TIMEOUT:-7200}
export CARVE_TEST_TIMEOUT
steps=${TORTURE_STEPS:-tests nocaps ui sanitize kpi commits}
for s in $steps; do
	case $s in
	tests | nocaps | ui | sanitize | kpi | commits) ;;
	*)
		echo "torture: no step $s (tests nocaps ui sanitize kpi commits)" >&2
		exit 2
		;;
	esac
done
# step <name> <text>: whether to run the step, after the time of the last
last='' t0=''
step() {
	[ -z "$last" ] || echo "== $last: $(($(date +%s) - t0)) s"
	last=''
	t0=$(date +%s)
	case " $steps " in *" $1 "*) ;; *) return 1 ;; esac
	last=$1
	echo "== $2"
}

# kpi_note: the result of the KPIs on the kernel as a note of HEAD
# (refs/notes/carve-kpi, local) for tools/release-ready.sh, when the work
# tree is HEAD
kpi_note() {
	if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
		echo "no KPI note: the work tree is not HEAD"
		return
	fi
	case $bad in *kpi*) r=failed ;; *) r=ok ;; esac
	git notes --ref=carve-kpi add -f -m "commit $(git rev-parse HEAD)
result $r
date $(date -u +%Y-%m-%dT%H:%M:%SZ)
machine $(uname -sm)" HEAD && echo "KPI note: result $r"
}

if step tests "every test, the long fuzz and every crash"; then
	FUZZ_ITERS=${FUZZ_ITERS:-5000} CRASH_ITERS=${CRASH_ITERS:-200} \
		CRASH_MODES="before after step gone" sh tests/run.sh torture "$@" ||
		bad="$bad tests"
fi

if step nocaps "every test without the features of a newer git"; then
	# the no-cap flag of every row of src/base/gitver.c (a row that may
	# not be switched off ignores it), so that the ways of an older git
	# run too
	caps=$(./git-carve --version | awk '/^  / { print "no-cap-" $1 }' |
		tr '\n' ',' | sed 's/,$//')
	GIT_CARVE_TEST_FLAGS=$caps sh tests/run.sh nocaps "$@" ||
		bad="$bad nocaps"
fi

if step ui "the TUI tests again ${TORTURE_REPEAT:-3} times"; then
	i=1
	while [ "$i" -le "${TORTURE_REPEAT:-3}" ]; do
		sh tests/run.sh ui tests/ui/*.sh || bad="$bad ui-$i"
		i=$((i + 1))
	done
fi

if step sanitize "every test under the sanitizers"; then
	# leak checks are not supported on macOS
	case $(uname) in
	Darwin) ASAN_OPTIONS=detect_leaks=0 && export ASAN_OPTIONS ;;
	esac
	make -s clean && make -s -j"$jobs" SANITIZE=1 check-build >/dev/null &&
		FUZZ_ITERS=${SAN_FUZZ_ITERS:-1000} \
			CRASH_MODES="before after step gone" \
			sh tests/run.sh sanitize "$@" || bad="$bad sanitize"
	make -s clean && make -s -j"$jobs" check-build >/dev/null ||
		bad="$bad rebuild"
fi

if step kpi "the KPIs against their baselines"; then
	make -s kpi || bad="$bad kpi"
	if [ -n "$kernel" ]; then
		make -s kpi-actions ACTIONS_KERNEL="$kernel" ||
			bad="$bad kpi-actions"
		KPI_KERNEL=$kernel KPI_FROM=v7.1 KPI_TO=v7.2 make -s kpi ||
			bad="$bad kpi-kernel"
		kpi_note
	else
		case " ${CARVE_SKIP_TOOLS:-} " in
		*" kernel "*) echo "SKIP kernel: the actions on a kernel tree" ;;
		*)
			echo "no kernel checkout for the KPIs: give" \
			"ACTIONS_KERNEL=<linux repo>, or name kernel in CARVE_SKIP_TOOLS"
			bad="$bad kpi-kernel"
			;;
		esac
	fi
fi

if step commits "every commit since the last tag"; then
	sh tests/check-commits.sh || bad="$bad commits"
fi
step end ""

[ -z "$bad" ] || { echo "torture FAILED:$bad"; exit 1; }
echo "torture: ok"
