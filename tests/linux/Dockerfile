# Linux for make check, torture, lint and analyze (tests/linux/run.sh).
# BASE picks the release of Ubuntu or Debian, and with it the git that the
# tests run.
ARG BASE=ubuntu:24.04
FROM ${BASE}
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
	build-essential gcc clang libclang-rt-dev libncurses-dev tmux pkg-config git \
	perl python3 python3-pip python3-venv shellcheck codespell cppcheck cloc \
	valgrind vim ca-certificates locales && \
	sed -i 's/^# *\(en_US.UTF-8\)/\1/' /etc/locale.gen && locale-gen && \
	rm -rf /var/lib/apt/lists/*
RUN python3 -m venv /opt/tools && \
	/opt/tools/bin/pip install --no-cache-dir lizard==1.26.0 'clang-tidy==22.*' \
	'clang-format==22.*'
ENV PATH=/opt/tools/bin:$PATH LANG=en_US.UTF-8
RUN useradd -m carve
USER carve
WORKDIR /home/carve
