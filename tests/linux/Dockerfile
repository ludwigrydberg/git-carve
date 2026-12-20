# Linux for make check, torture, lint and analyze (tests/linux/run.sh).
# BASE picks the release of Ubuntu or Debian, and with it the git that the
# tests run. GIT_COMMIT, a commit of git's own repository, builds that git
# into /usr/local instead, which comes first in PATH.
ARG BASE=ubuntu:24.04
FROM ${BASE}
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
	build-essential gcc clang libclang-rt-dev libncurses-dev tmux pkg-config git \
	perl python3 python3-pip python3-venv shellcheck codespell cppcheck cloc \
	valgrind vim ca-certificates locales zlib1g-dev libssl-dev procps jq && \
	sed -i 's/^# *\(en_US.UTF-8\)/\1/' /etc/locale.gen && locale-gen && \
	rm -rf /var/lib/apt/lists/*
RUN python3 -m venv /opt/tools && \
	/opt/tools/bin/pip install --no-cache-dir lizard==1.26.0 'clang-tidy==22.*' \
	'clang-format==22.*'
ENV PATH=/opt/tools/bin:$PATH LANG=en_US.UTF-8
# a git built from source (run.sh -g), without the parts in Rust that
# git 2.55 and newer build by default (NO_RUST, unknown to older gits)
ARG GIT_COMMIT=
RUN if [ -n "$GIT_COMMIT" ]; then \
	mkdir /tmp/git && cd /tmp/git && git init -q && \
	git fetch -q --depth 1 https://github.com/git/git "$GIT_COMMIT" && \
	git checkout -q FETCH_HEAD && \
	make -s -j"$(nproc)" prefix=/usr/local NO_GETTEXT=1 NO_TCLTK=1 \
		NO_CURL=1 NO_EXPAT=1 NO_PYTHON=1 NO_RUST=1 install >/dev/null && \
	cd / && rm -rf /tmp/git && /usr/local/bin/git --version; fi
RUN useradd -m carve
USER carve
WORKDIR /home/carve
