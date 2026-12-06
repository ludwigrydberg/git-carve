/* SPDX-License-Identifier: MIT */
/* What fuzz.c shares with reshape.c. */
#ifndef CARVE_FUZZ_H
#define CARVE_FUZZ_H
#include <stdint.h>

#include "base/git.h"
#include "read/diff.h"

struct text {
	char **lines;
	size_t n, alloc;
	bool final_eol;
};

extern struct repo repo;
extern const char *cur_path;
extern unsigned long cur_iter;
extern uint64_t cur_seed;
extern uint64_t rng_state;
extern bool unique_mode;

int rnd_n(int n);
void text_push(struct text *t, const char *s);
void text_insert(struct text *t, size_t at, const char *s);
void text_remove(struct text *t, size_t at);
void random_line(char *buf, size_t sz);
void text_free(struct text *t);
void parse_text(const char *buf, size_t len, struct text *t);
void text_serialize(const struct text *t, struct strbuf *sb);
void model(const struct text *base, const struct fdiff *fd, bool unstage,
	   struct strbuf *out);
size_t random_selection(struct fdiff *fd, struct strbuf *spec, bool all);
void fatal(const char *what);
char *rev(const char *spec);

/* reshape.c: drop, move, squash, squash into and absorb (I10 to I14) */
bool reshape_iteration(unsigned long it, uint64_t seed);
void reshape_report(void);
#endif
