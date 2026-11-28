/* SPDX-License-Identifier: MIT */
#ifndef CARVE_TESTPOINT_H
#define CARVE_TESTPOINT_H

#include <stdbool.h>

/*
 * A point where a test stops git carve at an exact step, to run another
 * process in between: with GIT_CARVE_PAUSE set to "<name>:<dir>", or
 * several names joined by +, test_point(name) writes to the fifo <dir>/at (the test, reading it,
 * knows git carve is there) and waits until the test writes to the fifo
 * <dir>/go. Nothing happens otherwise, and it costs one getenv.
 */
void test_point(const char *name);
/*
 * Whether a test set name in GIT_CARVE_TEST_FLAGS (names separated by
 * commas), to take a path a test cannot bring about otherwise, such as
 * other-fs (the state directory on another file system than the work
 * tree), bound-copy-fails (no private copy of a bound index) or
 * index-copy-fails (no private copy of the index at all). False otherwise.
 */
bool test_flag(const char *name);

#endif
