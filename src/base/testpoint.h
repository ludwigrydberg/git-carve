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
 *
 * Each point is also a place to kill git carve, as a crash between its own
 * steps. With GIT_CARVE_KILL_AT set to "<n>:<file>", every point reached
 * adds its name to the file as a line, and the n-th kills git carve with
 * SIGKILL (a new file for each run, as the lines are the count). The lines tell the test how many points a run has. With a
 * point's name for n, the first point of that name kills it.
 */
void test_point(const char *name);
/*
 * Whether a test set name in GIT_CARVE_TEST_FLAGS (names separated by
 * commas), to take a path a test cannot bring about otherwise, such as
 * other-fs (the state directory on another file system than the work
 * tree), bound-copy-fails (no private copy of a bound index) or
 * index-copy-fails (no private copy of the index at all), no-fast-move
 * (a move through the rebase where it would go without one), or
 * check-index-tree (a transaction checks the tree it made from the
 * changed entries against write-tree and fails on a difference, a move
 * without a rebase warns), or undo-pause-held (the TUI writes the undo
 * entries of line keys only at another command or when it quits, never
 * after a pause, so that a count of keys typed apart is no race). False
 * otherwise.
 */
bool test_flag(const char *name);
/* Whether the flag prefix followed by name is set, as test_flag. */
bool test_flag_of(const char *prefix, const char *name);

#endif
