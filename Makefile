# SPDX-License-Identifier: MIT
# The git-carve build, described in README.md. On macOS set
#   PKG_CONFIG_PATH="$(brew --prefix ncurses)/lib/pkgconfig"

VERSION := 1.6.0
# On a release tag v$(VERSION) the version is "1.0.0", after it
# "1.0.0-3-gabc1234" (git describe without the v), and with no tag at all
# "1.0.0-gabc1234".
GIT_DESC := $(shell git describe --tags --match 'v[0-9]*' --dirty 2>/dev/null)
GIT_VERSION := $(shell git describe --always --dirty 2>/dev/null)
ifneq ($(GIT_DESC),)
FULL_VERSION := $(patsubst v%,%,$(GIT_DESC))
else ifneq ($(GIT_VERSION),)
FULL_VERSION := $(VERSION)-g$(GIT_VERSION)
else
FULL_VERSION := $(VERSION)
endif

CC ?= cc
PKG_CONFIG ?= pkg-config
PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
MANDIR ?= $(PREFIX)/share/man
# where make install-share puts the Vim plugin, and where git carve
# install-vim looks for it (a package passes a path that stays the same
# over upgrades, such as Homebrew's opt)
SHAREDIR ?= $(PREFIX)/share/git-carve
DATADIR ?= $(SHAREDIR)
DESTDIR ?=

NCURSES_PC := $(shell $(PKG_CONFIG) --exists ncursesw && echo ncursesw || \
		($(PKG_CONFIG) --exists ncurses && echo ncurses))
ifeq ($(NCURSES_PC),)
$(warning pkg-config found neither ncursesw nor ncurses; guessing -lncursesw)
NCURSES_CFLAGS :=
NCURSES_LIBS := -lncursesw
else
NCURSES_CFLAGS := $(shell $(PKG_CONFIG) --cflags $(NCURSES_PC))
NCURSES_LIBS := $(shell $(PKG_CONFIG) --libs $(NCURSES_PC))
endif

CFLAGS ?= -O2 -g
WERROR ?= 1
WARN := -Wall -Wextra -Wshadow -Wno-unused-parameter
# what gcc and clang both check without a finding in the tree, so that
# none comes in (-Wwrite-strings and -Wcast-qual are left out, the test
# tables put string constants in char pointers)
WARN += -Wmissing-prototypes -Wstrict-prototypes -Wmissing-declarations \
	-Wold-style-definition -Wredundant-decls -Wvla -Wundef \
	-Wpointer-arith -Wcast-align -Wdouble-promotion -Wformat=2 \
	-Wimplicit-fallthrough -Wunused-macros
ifeq ($(WERROR),1)
WARN += -Werror
endif
ALL_CFLAGS := -std=gnu11 $(WARN) $(CFLAGS) -DCARVE_VERSION='"$(FULL_VERSION)"' \
	-DCARVE_DATADIR='"$(DATADIR)"'
ALL_LDFLAGS := $(LDFLAGS)

ifeq ($(COVERAGE),1)
ALL_CFLAGS += --coverage
ALL_LDFLAGS += --coverage
endif

ifeq ($(SANITIZE),1)
ALL_CFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer \
	      -fno-sanitize-recover=undefined
ALL_LDFLAGS += -fsanitize=address,undefined
endif

# Every .c under src/ is built. The TUI's are under src/ui/, the CLI's
# under src/cli/, the server's for editors under src/serve/, and the rest
# is the core they all link.
ALL_SRCS := $(sort $(shell find src -name '*.c'))
UI_SRCS := $(filter src/ui/%,$(ALL_SRCS))
CLI_SRCS := $(filter src/cli/%,$(ALL_SRCS))
SERVE_SRCS := $(filter src/serve/%,$(ALL_SRCS))
CORE_SRCS := $(filter-out $(UI_SRCS) $(CLI_SRCS) $(SERVE_SRCS),$(ALL_SRCS))
CORE_OBJS := $(CORE_SRCS:.c=.o)
UI_OBJS := $(UI_SRCS:.c=.o)
CLI_OBJS := $(CLI_SRCS:.c=.o)
SERVE_OBJS := $(SERVE_SRCS:.c=.o)
HDRS := $(sort $(shell find src -name '*.h'))
# what clang-format and tools/style.pl check
STYLE_FILES = $(ALL_SRCS) $(HDRS) tests/unit/*.c tests/unit/*.h tests/fuzz/*.c \
	tests/fuzz/*.h

UNIT_SRCS := $(wildcard tests/unit/test_*.c)
UNIT_BINS := $(UNIT_SRCS:.c=)
FUZZ_BIN := tests/fuzz/fuzz

# Rebuild everything when flags change (e.g. SANITIZE=1 after a plain build).
# The targets that only copy the plugin or print a list leave the stamp
# alone. They install what was built, and a test that runs one beside the
# others rebuilds nothing under their feet (SHAREDIR changes the flags
# through DATADIR, and the tests of make check SANITIZE=1 run outside make).
FLAGS_STAMP := .build-flags
FLAGS_NOW := $(CC) $(ALL_CFLAGS) $(ALL_LDFLAGS) $(NCURSES_CFLAGS)
COPY_GOALS := install-share install-vim uninstall-vim vim-plugin \
	print-check-tests
ifneq ($(if $(MAKECMDGOALS),$(filter-out $(COPY_GOALS),$(MAKECMDGOALS)),all),)
$(shell echo '$(FLAGS_NOW)' | cmp -s - $(FLAGS_STAMP) || \
	echo '$(FLAGS_NOW)' > $(FLAGS_STAMP))
endif

# The stamp is written above while parsing, and make 3.81 (on macOS) may
# not see it as existing yet. It gets an empty rule. There are no built-in
# rules either, since a silent fallback to "cc -c" would build without our
# flags.
$(FLAGS_STAMP): ;
.SUFFIXES:

all: git-carve git-carve-cli git-carve-serve

git-carve: $(UI_OBJS) $(CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $(UI_OBJS) $(CORE_OBJS) \
		$(ALL_LDFLAGS) $(NCURSES_LIBS)

# The commands the tests drive, without curses and not installed by default.
git-carve-cli: $(CLI_OBJS) $(CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $(CLI_OBJS) $(CORE_OBJS) $(ALL_LDFLAGS)

# The server for editors (the Vim plugin), without curses.
git-carve-serve: $(SERVE_OBJS) $(CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $(SERVE_OBJS) $(CORE_OBJS) $(ALL_LDFLAGS)

# Each object lists the headers it includes in its .d file. Only the TUI's
# objects need the curses headers.
src/ui/%.o: OBJ_CFLAGS = $(NCURSES_CFLAGS)
%.o: %.c $(FLAGS_STAMP)
	$(CC) $(ALL_CFLAGS) $(OBJ_CFLAGS) -Isrc -MMD -MP -c -o $@ $<

-include $(ALL_SRCS:.c=.d)

# The unit tests of the TUI link all of it but main.o, and curses. They
# draw on a screen that newterm makes on /dev/null.
TUI_UNIT_BINS := tests/unit/test_keys tests/unit/test_text tests/unit/test_layout
TUI_TEST_OBJS := $(filter-out src/ui/main.o,$(UI_OBJS))
$(TUI_UNIT_BINS): tests/unit/%: tests/unit/%.c tests/unit/unit.h \
		$(TUI_TEST_OBJS) $(CORE_OBJS) $(HDRS)
	$(CC) $(ALL_CFLAGS) $(NCURSES_CFLAGS) -Isrc -o $@ $< $(TUI_TEST_OBJS) \
		$(CORE_OBJS) $(ALL_LDFLAGS) $(NCURSES_LIBS)

tests/unit/test_%: tests/unit/test_%.c tests/unit/unit.h $(CORE_OBJS) $(HDRS)
	$(CC) $(ALL_CFLAGS) -Isrc -o $@ $< $(CORE_OBJS) $(ALL_LDFLAGS)

FUZZ_SRCS := tests/fuzz/fuzz.c tests/fuzz/reshape.c
$(FUZZ_BIN): $(FUZZ_SRCS) tests/fuzz/fuzz.h $(CORE_OBJS) $(HDRS)
	$(CC) $(ALL_CFLAGS) -Isrc -o $@ $(FUZZ_SRCS) $(CORE_OBJS) $(ALL_LDFLAGS)

# The tests, then lint and the static analysis (a tool that is missing
# says SKIP). Every test runs side by side in one run, the long ones in
# parts, the slowest first, in a few minutes. It runs fewer fuzz
# iterations and crashes than make torture. The perf
# tests compare git processes here and times only in make kpi.
# check-<stage> runs one stage of tests.
FUZZ_PARTS := 1 2 3 4 5 6 7 8
# the long scenarios, each in three parts
SHARDED := tests/scenario/hostile-config.sh tests/scenario/crash.sh \
	tests/scenario/rollback.sh
SCENARIO_TESTS = $(filter-out $(SHARDED),$(wildcard tests/scenario/*.sh)) \
	$(foreach t,$(SHARDED),$(t)@1/3 $(t)@2/3 $(t)@3/3)
CHECK_TESTS = $(addprefix unit:,$(UNIT_BINS)) \
	$(addprefix scenario:,$(SCENARIO_TESTS)) \
	$(foreach k,$(FUZZ_PARTS),fuzz:tests/fuzz/fuzz.sh@$(k)/8) \
	$(addprefix ui:,$(wildcard tests/ui/*.sh)) \
	$(addprefix perf:,$(wildcard tests/perf/*.sh))

check-build: $(UNIT_BINS) $(FUZZ_BIN) git-carve git-carve-cli git-carve-serve

check: check-build
	@FUZZ_ITERS=$${FUZZ_ITERS:-200} CRASH_ITERS=$${CRASH_ITERS:-8} \
		CRASH_MODES="$${CRASH_MODES:-before step gone}" \
		sh tests/run.sh check $(CHECK_TESTS)
	@sh tools/quality.sh lint
	@sh tools/quality.sh analyze

# make check with 25 times the fuzzing and every crash point, the TUI
# tests three more times, everything under the sanitizers, and every
# commit since the last tag built (tests/torture.sh). CI runs it on
# release-* branches and once a week. check-commits does the last alone
# (BASE=<commit>, UNIT=1 for the unit tests of each, CHECK=1 for make
# check on each).
torture: check-build
	@sh tests/torture.sh $(CHECK_TESTS)

# make check and make torture in Linux containers (Docker), with the git
# of Ubuntu 24.04, Debian 13 and Ubuntu 26.04, gcc and clang
# (tests/linux/run.sh).
# the oldest git that git carve takes (src/base/gitver.h)
GIT_MIN := $(shell sed -n 's/^\#define GIT_MIN_MAJOR //p' src/base/gitver.h).$(shell \
	sed -n 's/^\#define GIT_MIN_MINOR //p' src/base/gitver.h).0

# the gits of three distributions, and the oldest git carve takes, built
check-linux:
	@rc=0; sh tests/linux/run.sh check || rc=1; \
	sh tests/linux/run.sh -g v$(GIT_MIN) -c gcc check || rc=1; exit $$rc
torture-linux:
	@sh tests/linux/run.sh torture

check-commits:
	@sh tests/check-commits.sh $(BASE)

# the tests of make check, for tools/testmap.sh and tools/check-fast.sh
print-check-tests:
	@echo $(CHECK_TESTS)

# which tests run which source files, the map of check-fast (as long as
# make check)
testmap:
	@sh tools/testmap.sh

# the tests a change can affect, from the map (tools/check-fast.sh): BASE
# is what the change is against (HEAD, with the work tree), DRY=1 lists
# the tests and why without running them
check-fast: check-build
	@FUZZ_ITERS=$${FUZZ_ITERS:-200} CRASH_ITERS=$${CRASH_ITERS:-8} \
		CRASH_MODES="$${CRASH_MODES:-before step gone}" \
		sh tools/check-fast.sh $(if $(DRY),--dry-run) $(BASE)

check-unit: $(UNIT_BINS)
	@sh tests/run.sh unit $(UNIT_BINS)

check-scenario: git-carve git-carve-cli git-carve-serve
	@sh tests/run.sh scenario $(SCENARIO_TESTS)

check-fuzz: git-carve git-carve-cli git-carve-serve $(FUZZ_BIN)
	@FUZZ_ITERS=$${FUZZ_ITERS:-400} sh tests/run.sh fuzz \
		$(foreach k,$(FUZZ_PARTS),tests/fuzz/fuzz.sh@$(k)/8)

check-ui: git-carve git-carve-cli git-carve-serve
	@sh tests/run.sh ui tests/ui/*.sh

check-perf: git-carve git-carve-cli git-carve-serve
	@JOBS=1 sh tests/run.sh perf tests/perf/*.sh

# The KPI suite on a huge change set (tests/perf/kpi.sh) compares the
# median of three runs, timings and git processes, with the baseline.
# kpi-save makes the medians the baseline.
kpi: git-carve git-carve-cli
	@rm -rf .kpi-runs && mkdir .kpi-runs && \
	for i in 1 2 3; do \
		KPI_FULL=1 KPI_RESULTS=$(CURDIR)/.kpi-runs/$$i sh tests/perf/kpi.sh || exit 1; \
	done && \
	awk -f tests/perf/median.awk .kpi-runs/1 .kpi-runs/2 .kpi-runs/3 \
		>.kpi-runs/median && \
	KPI_FULL=1 KPI_CHECK=$(CURDIR)/.kpi-runs/median sh tests/perf/kpi.sh; \
	rc=$$?; rm -rf .kpi-runs; exit $$rc

# every step of tests/perf/actions.sh on a Linux checkout, against the
# targets of tests/perf/targets.txt: make kpi-actions ACTIONS_KERNEL=<repo>
kpi-actions: git-carve git-carve-cli git-carve-serve
	@test -n "$(ACTIONS_KERNEL)" || { echo "give ACTIONS_KERNEL=<linux repo>"; exit 2; }
	@ACTIONS_KERNEL="$(ACTIONS_KERNEL)" sh tests/perf/actions.sh

# the instructions of git carve itself in every step of
# tests/perf/actions.sh, under cachegrind, against
# tests/perf/instructions.txt (the Linux job of CI)
kpi-insn: git-carve git-carve-cli git-carve-serve
	@ACTIONS_INSN=1 sh tests/perf/actions.sh

# the median of three runs, as one run can be far off, into the baseline
# of the generated tree or with KPI_KERNEL that of the kernel
KPI_BASE = tests/perf/$(if $(KPI_KERNEL),kpi-kernel.txt,kpi-full.txt)
kpi-save: git-carve git-carve-cli
	@rm -rf .kpi-runs && mkdir .kpi-runs && \
	for i in 1 2 3; do \
		KPI_FULL=1 KPI_RESULTS=$(CURDIR)/.kpi-runs/$$i sh tests/perf/kpi.sh || exit 1; \
	done && \
	awk -f tests/perf/median.awk .kpi-runs/1 .kpi-runs/2 .kpi-runs/3 \
		>$(KPI_BASE) && \
	rm -rf .kpi-runs && echo "saved the medians as $(KPI_BASE)"

# the gits of one step of tests/perf/actions.sh with their times and what
# takes the time inside them, and the times of every step: make profile
# STEP=drop, on the kernel with ACTIONS_KERNEL=<linux repo>
profile: git-carve-cli git-carve-serve
	@ACTIONS_SHOW="$(STEP)" ACTIONS_TIMES=1 ACTIONS_RUNS=1 \
		ACTIONS_KERNEL="$(ACTIONS_KERNEL)" sh tests/perf/actions.sh

fuzz: git-carve git-carve-cli $(FUZZ_BIN)
	@FUZZ_ITERS=$${FUZZ_ITERS:-5000} sh tests/run.sh fuzz tests/fuzz/*.sh

install: git-carve
	mkdir -p $(DESTDIR)$(BINDIR) $(DESTDIR)$(MANDIR)/man1
	cp git-carve $(DESTDIR)$(BINDIR)/git-carve
	chmod 755 $(DESTDIR)$(BINDIR)/git-carve
	cp docs/git-carve.1 $(DESTDIR)$(MANDIR)/man1/git-carve.1
	chmod 644 $(DESTDIR)$(MANDIR)/man1/git-carve.1

# Only for scripting against the internal commands.
install-cli: git-carve-cli
	mkdir -p $(DESTDIR)$(BINDIR) $(DESTDIR)$(MANDIR)/man1
	cp git-carve-cli $(DESTDIR)$(BINDIR)/git-carve-cli
	chmod 755 $(DESTDIR)$(BINDIR)/git-carve-cli
	cp docs/git-carve-cli.1 $(DESTDIR)$(MANDIR)/man1/git-carve-cli.1
	chmod 644 $(DESTDIR)$(MANDIR)/man1/git-carve-cli.1

# The Vim plugin for git carve install-vim to link to, with its help tags
# (as Vim's helptags makes them, without Vim). It finds git-carve-serve
# in PATH (make install-serve).
install-share:
	@if [ -f "$(DESTDIR)$(SHAREDIR)/vim/plugin/carve.vim" ]; then \
		rm -rf "$(DESTDIR)$(SHAREDIR)/vim"; fi
	mkdir -p "$(DESTDIR)$(SHAREDIR)/vim"
	cp -R vim/autoload vim/doc vim/plugin vim/syntax "$(DESTDIR)$(SHAREDIR)/vim/"
	cd "$(DESTDIR)$(SHAREDIR)/vim/doc" && for f in *.txt; do \
		awk -v f="$$f" -f "$(CURDIR)/tools/helptags.awk" "$$f"; done | \
		LC_ALL=C sort -u >tags

# The Vim plugin as a Vim package with git-carve-serve in it, which the
# plugin finds there: no sudo, no PATH, and the two always match. make
# install-vim again updates both. Only a directory that holds the plugin
# is removed first.
VIMDIR ?= $(HOME)/.vim/pack/git-carve/start/carve
install-vim: git-carve-serve
	@if [ -f "$(DESTDIR)$(VIMDIR)/plugin/carve.vim" ]; then \
		rm -rf "$(DESTDIR)$(VIMDIR)"; fi
	mkdir -p "$(DESTDIR)$(VIMDIR)/bin"
	cp -R vim/autoload vim/doc vim/plugin vim/syntax "$(DESTDIR)$(VIMDIR)/"
	cp git-carve-serve "$(DESTDIR)$(VIMDIR)/bin/git-carve-serve"
	chmod 755 "$(DESTDIR)$(VIMDIR)/bin/git-carve-serve"
	vim -u NONE -es -c 'helptags $(DESTDIR)$(VIMDIR)/doc' -c q || true

uninstall-vim:
	@if [ -f "$(DESTDIR)$(VIMDIR)/plugin/carve.vim" ]; then \
		rm -rf "$(DESTDIR)$(VIMDIR)"; fi

# The plugin in this checkout for a plugin manager that loads vim/ (with
# vim-plug: Plug 'ludwigrydberg/git-carve', {'rtp': 'vim', 'do': 'make
# vim-plugin'}): git-carve-serve into vim/bin, where the plugin finds it.
vim-plugin: git-carve-serve
	mkdir -p vim/bin
	cp git-carve-serve vim/bin/git-carve-serve

# git-carve-serve for other editors, and its man page.
install-serve: git-carve-serve
	mkdir -p $(DESTDIR)$(BINDIR) $(DESTDIR)$(MANDIR)/man1
	cp git-carve-serve $(DESTDIR)$(BINDIR)/git-carve-serve
	chmod 755 $(DESTDIR)$(BINDIR)/git-carve-serve
	cp docs/git-carve-serve.1 $(DESTDIR)$(MANDIR)/man1/git-carve-serve.1
	chmod 644 $(DESTDIR)$(MANDIR)/man1/git-carve-serve.1

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/git-carve $(DESTDIR)$(BINDIR)/git-carve-cli \
		$(DESTDIR)$(BINDIR)/git-carve-serve \
		$(DESTDIR)$(MANDIR)/man1/git-carve.1 \
		$(DESTDIR)$(MANDIR)/man1/git-carve-cli.1 \
		$(DESTDIR)$(MANDIR)/man1/git-carve-serve.1

# Source tarball of the committed tree.
dist:
	git archive --format=tar.gz --prefix=git-carve-$(VERSION)/ \
		-o git-carve-$(VERSION).tar.gz HEAD

# Local quality checks (tools/quality.sh). A missing tool fails them
# unless CARVE_SKIP_TOOLS names it.
lint analyze coverage fuzz-long sizes:
	@sh tools/quality.sh $@

format:
	@cf=$$(sh tools/clang-format.sh) || { echo "format: $$cf" >&2; exit 1; }; \
	$$cf -i $(STYLE_FILES)

clean:
	rm -f git-carve git-carve-cli git-carve-serve vim/bin/git-carve-serve $(UNIT_BINS) $(FUZZ_BIN) $(FLAGS_STAMP) \
		tests/*/*.gc??
	find src \( -name '*.o' -o -name '*.d' -o -name '*.gc??' \) \
		-exec rm -f {} +
	rm -rf tests/unit/*.dSYM tests/fuzz/*.dSYM *.dSYM

.PHONY: install-share install-vim uninstall-vim vim-plugin install-serve all check check-build check-fast testmap print-check-tests torture check-linux torture-linux check-commits check-unit check-scenario check-fuzz check-ui check-perf kpi kpi-actions kpi-insn kpi-save profile fuzz install install-cli uninstall dist format clean lint analyze \
	coverage fuzz-long sizes
