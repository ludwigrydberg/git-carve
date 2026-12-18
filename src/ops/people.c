// SPDX-License-Identifier: MIT
/*
 * The people of the trailers in the history, for the trailer menu to
 * offer: one git log of the recent commits' trailer blocks.
 */
#include "ops/people.h"
#include "base/revs.h"
#include "base/config.h"
#include "ops/trailer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Whether the trailer token names a person (the kinds of trailers_kinds). */
static bool person_token(const char *token, size_t n)
{
	size_t i;

	for (i = 0; i < ntrailer_kinds; i++)
		if (trailer_kinds[i].value != TV_COMMIT &&
		    trailer_kinds[i].value != TV_TEXT &&
		    strlen(trailer_kinds[i].token) == n &&
		    !strncasecmp(trailer_kinds[i].token, token, n))
			return true;
	return n == 2 && !strncasecmp(token, "Cc", 2);
}

struct person {
	char *who;
	size_t n;
};

static int by_count(const void *a, const void *b)
{
	const struct person *x = a, *y = b;

	if (x->n != y->n)
		return x->n < y->n ? 1 : -1;
	return strcmp(x->who, y->who);
}

static void count_person(struct person **p, size_t *n, size_t *alloc,
			 const char *who, size_t len)
{
	size_t i;

	for (i = 0; i < *n; i++)
		if (strlen((*p)[i].who) == len &&
		    !strncmp((*p)[i].who, who, len)) {
			(*p)[i].n++;
			return;
		}
	ALLOC_GROW(*p, *n + 1, *alloc);
	(*p)[*n].who = xstrndup(who, len);
	(*p)[(*n)++].n = 1;
}

/* The email of "Name <email>", its length into len. */
static const char *email_of(const char *who, size_t *len)
{
	const char *lt = strrchr(who, '<'), *gt = lt ? strchr(lt, '>') : NULL;

	*len = gt ? (size_t)(gt - lt - 1) : 0;
	return gt ? lt + 1 : "";
}

static bool same_email(const char *a, const char *b)
{
	size_t na, nb;
	const char *ea = email_of(a, &na), *eb = email_of(b, &nb);

	return na && na == nb && !strncasecmp(ea, eb, na);
}

int trailer_people(struct repo *r, size_t count, struct argv *out, bool *you)
{
	char *me = repo_committer_set(r);
	struct strbuf log = STRBUF_INIT;
	size_t n = 0, alloc = 0, i;
	struct person *p = NULL;
	const char *s, *end;
	char num[32];

	*you = false;
	snprintf(num, sizeof(num), "-n%zu", count);
	if (git_out(r, &log, "log", "--no-color", num,
		    "--format=%(trailers:unfold,separator=%x1e)", "HEAD", "--",
		    NULL)) {
		/* an unborn HEAD has no history yet, and only you to offer */
		if (have_head(r)) {
			free(me);
			sb_release(&log);
			return -1;
		}
		sb_reset(&r->err);
		sb_reset(&log);
	}
	s = sb_str(&log);
	end = s + log.len;
	while (s < end) {
		const char *e = s + strcspn(s, "\x1e\n"), *c, *v;

		c = memchr(s, ':', (size_t)(e - s));
		v = c ? c + 1 : e;
		while (v < e && *v == ' ')
			v++;
		/* people have an email */
		if (c && person_token(s, (size_t)(c - s)) &&
		    memchr(v, '@', (size_t)(e - v)) && e[-1] == '>')
			count_person(&p, &n, &alloc, v, (size_t)(e - v));
		s = e < end ? e + 1 : e;
	}
	/* glibc wants a non-null array even for none */
	if (n)
		qsort(p, n, sizeof(*p), by_count);
	if (me) {
		argv_push(out, me);
		*you = true;
	}
	for (i = 0; i < n; i++) {
		if (!me || !same_email(p[i].who, me))
			argv_push(out, p[i].who);
		free(p[i].who);
	}
	free(p);
	free(me);
	sb_release(&log);
	return 0;
}
