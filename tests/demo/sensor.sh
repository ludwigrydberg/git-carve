#!/bin/sh
# SPDX-License-Identifier: MIT
# The sensor exercise in a new repository <dir>: a base tagged
# demo-base, "sensor: read temperature" adding sensor.c and "docs:
# describe temperature units" changing the README, and in the work tree
# two adjacent lines added in read_temp: the guard a review asks for and
# a comment that belongs in a cleanup. The task is to move the guard into
# "sensor: read temperature" and leave the comment. Its own name and
# dates give the same commit ids every time. The tour test
# (tests/ui/tour.sh) and the demo run it.
set -e
d=${1:?usage: sensor.sh <new directory>}
[ ! -e "$d" ] || {
	echo "sensor.sh: $d exists" >&2
	exit 1
}
GIT_AUTHOR_NAME="Demo User" GIT_AUTHOR_EMAIL=demo@example.com
GIT_COMMITTER_NAME=$GIT_AUTHOR_NAME GIT_COMMITTER_EMAIL=$GIT_AUTHOR_EMAIL
GIT_AUTHOR_DATE='2026-12-01T10:00:00Z' GIT_COMMITTER_DATE=$GIT_AUTHOR_DATE
export GIT_AUTHOR_NAME GIT_AUTHOR_EMAIL GIT_COMMITTER_NAME GIT_COMMITTER_EMAIL
export GIT_AUTHOR_DATE GIT_COMMITTER_DATE
git init -q "$d"
cd "$d"
git symbolic-ref HEAD refs/heads/main
git config user.name "$GIT_AUTHOR_NAME"
git config user.email "$GIT_AUTHOR_EMAIL"

printf 'sensor: a tiny temperature sensor driver\n' >README
printf 'int read_temp(int raw);\n' >sensor.h
git add README sensor.h
git commit -q -m "sensor: add the header"
git tag demo-base

cat >sensor.c <<'EOF'
#include "sensor.h"

int read_temp(int raw)
{
    return raw / 10;
}
EOF
git add sensor.c
git commit -q -m "sensor: read temperature" \
	-m "Read the raw value in tenths of a degree and convert it."

printf '\nTemperatures are in whole degrees Celsius.\n' >>README
git commit -q -a -m "docs: describe temperature units"

cat >sensor.c <<'EOF'
#include "sensor.h"

int read_temp(int raw)
{
    if (raw < 0) return -1;
    /* Convert tenths to degrees. */
    return raw / 10;
}
EOF
