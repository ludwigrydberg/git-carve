// SPDX-License-Identifier: MIT
/*
 * The trailer block of a commit message, read as git's trailer.c reads it.
 * The first paragraph is the title and has none. The block is the last
 * paragraph when all its lines are trailers, or when one of them is a
 * Signed-off-by (or a cherry-pick note) and at least a quarter of them are
 * trailers. A trailer is a token of letters, digits and dashes, maybe
 * spaces, then a colon. A line that starts with a space or a tab goes on
 * the line before. The message ends before a "---" line, and comment and
 * blank lines at its end do not count.
 */
#include "shared/trailers.h"
#include "shared/message.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define COMMENT '#'

static const char *const git_prefixes[] = { "Signed-off-by: ",
					    "(cherry picked from commit " };

/* The end of the line at p (after its newline), within end. */
static const char *line_end(const char *p, const char *end)
{
	const char *nl = memchr(p, '\n', (size_t)(end - p));

	return nl ? nl + 1 : end;
}

static bool blank_line(const char *p, const char *end)
{
	for (; p < end && *p != '\n'; p++)
		if (!isspace((unsigned char)*p))
			return false;
	return true;
}

static bool has_prefix(const char *p, const char *end, const char *pre)
{
	size_t n = strlen(pre);

	return (size_t)(end - p) >= n && !memcmp(p, pre, n);
}

/*
 * Where the colon of a trailer is in the line at p, or -1: after a token
 * of letters, digits and dashes and maybe spaces, as find_separator.
 */
static long separator(const char *p, const char *end)
{
	bool space = false;
	const char *c;

	for (c = p; c < end && *c != '\n'; c++) {
		if (*c == ':')
			return c - p;
		if (!space && (isalnum((unsigned char)*c) || *c == '-'))
			continue;
		if (c != p && (*c == ' ' || *c == '\t')) {
			space = true;
			continue;
		}
		break;
	}
	return -1;
}

/* The end of the message: before a "---" line and the comments after. */
static size_t message_end(const char *msg, size_t len)
{
	const char *p, *end = msg + len, *tail = NULL;

	for (p = msg; p < end; p = line_end(p, end))
		if (has_prefix(p, end, "---") &&
		    (p + 3 == end || isspace((unsigned char)p[3]))) {
			end = p;
			break;
		}
	/* comment and blank lines at the end */
	for (p = msg; p < end; p = line_end(p, end)) {
		if (*p == COMMENT || blank_line(p, end)) {
			if (!tail)
				tail = p;
		} else {
			tail = NULL;
		}
	}
	return (size_t)((tail ? tail : end) - msg);
}

/* The start of the line before the one at p, or NULL at msg. */
static const char *line_before(const char *msg, const char *p)
{
	if (p <= msg)
		return NULL;
	p--; /* the newline of the line before */
	while (p > msg && p[-1] != '\n')
		p--;
	return p;
}

/* Where the trailer block of msg[0..len) starts, len for none. */
static size_t block_start(const char *msg, size_t len)
{
	const char *end = msg + len, *p, *title;
	int trailers = 0, text = 0, maybe = 0;
	bool known = false, spaces = true;
	size_t k;

	/* the first paragraph is the title */
	for (title = msg; title < end; title = line_end(title, end))
		if (*title != COMMENT && blank_line(title, end))
			break;
	for (p = line_before(msg, end); p && p >= title;
	     p = line_before(msg, p)) {
		if (*p == COMMENT) {
			text += maybe;
			maybe = 0;
			continue;
		}
		if (blank_line(p, end)) {
			if (spaces)
				continue;
			text += maybe;
			if ((known && trailers * 3 >= text) ||
			    (trailers && !text))
				return (size_t)(line_end(p, end) - msg);
			return len;
		}
		spaces = false;
		for (k = 0; k < sizeof(git_prefixes) / sizeof(*git_prefixes);
		     k++)
			if (has_prefix(p, end, git_prefixes[k]))
				break;
		if (k < sizeof(git_prefixes) / sizeof(*git_prefixes)) {
			trailers++;
			maybe = 0;
			known = true;
		} else if (separator(p, end) >= 1 &&
			   !isspace((unsigned char)*p)) {
			trailers++;
			maybe = 0;
		} else if (isspace((unsigned char)*p)) {
			maybe++;
		} else {
			text += 1 + maybe;
			maybe = 0;
		}
	}
	return len;
}

static void trim(struct strbuf *sb)
{
	sb_rtrim(sb);
	while (sb->len && isspace((unsigned char)sb->buf[0])) {
		memmove(sb->buf, sb->buf + 1, sb->len);
		sb->len--;
	}
}

/*
 * A line of the block into t, a continuation line into the last one
 * unless a comment line came between (cont false).
 */
static void push_line(struct trailers *t, const char *p, const char *e,
		      bool cont, size_t at)
{
	struct trailer *last = t->n && cont ? &t->t[t->n - 1] : NULL;
	struct strbuf v = STRBUF_INIT;
	long sep = separator(p, e);

	if (e > p && e[-1] == '\n')
		e--;
	if (last && isspace((unsigned char)*p)) {
		/* a continuation, unfolded to one space */
		while (p < e && isspace((unsigned char)*p))
			p++;
		sb_adds(&v, last->value);
		sb_addch(&v, ' ');
		sb_add(&v, p, (size_t)(e - p));
		trim(&v);
		free(last->value);
		last->value = sb_detach(&v);
		return;
	}
	t->t = xrealloc(t->t, (t->n + 1) * sizeof(*t->t));
	last = &t->t[t->n++];
	last->at = at;
	if (sep >= 1) {
		struct strbuf tok = STRBUF_INIT;

		sb_add(&tok, p, (size_t)sep);
		sb_rtrim(&tok);
		last->token = sb_detach(&tok);
		sb_add(&v, p + sep + 1, (size_t)(e - p - sep - 1));
	} else {
		last->token = NULL;
		sb_add(&v, p, (size_t)(e - p));
	}
	trim(&v);
	last->value = sb_detach(&v);
}

void trailers_parse(const char *msg, size_t len, struct trailers *out)
{
	const char *p, *end;
	bool cont = true;

	memset(out, 0, sizeof(*out));
	out->end = message_end(msg, len);
	out->start = block_start(msg, out->end);
	end = msg + out->end;
	for (p = msg + out->start; p < end; p = line_end(p, end)) {
		if (*p != COMMENT) {
			push_line(out, p, line_end(p, end), cont,
				  (size_t)(p - msg));
			out->t[out->n - 1].len =
				(size_t)(line_end(p, end) - msg) -
				out->t[out->n - 1].at;
		}
		cont = *p != COMMENT;
	}
	if (!out->n)
		out->start = out->end;
}

void trailers_release(struct trailers *t)
{
	size_t i;

	for (i = 0; i < t->n; i++) {
		free(t->t[i].token);
		free(t->t[i].value);
	}
	free(t->t);
	memset(t, 0, sizeof(*t));
}

/* Whether trailer x is line ("Token: value"), the token in any case. */
static bool same_trailer(const struct trailer *x, const char *line)
{
	const char *c = strchr(line, ':');
	size_t n = c ? (size_t)(c - line) : 0;
	const char *v = c ? c + 1 : "";

	while (*v == ' ')
		v++;
	return x->token && strlen(x->token) == n &&
	       !strncasecmp(x->token, line, n) && !strcmp(x->value, v);
}

/* Whether sb is empty of lines or ends with a blank one. */
static bool ends_blank(const struct strbuf *sb)
{
	const char *s = sb_str(sb), *p;

	if (!sb->len)
		return false;
	p = s + sb->len - 1; /* its newline */
	while (p > s && p[-1] != '\n')
		p--;
	return blank_line(p, s + sb->len);
}

bool trailers_add(const char *msg, size_t len, const char *line,
		  struct strbuf *out)
{
	struct trailers t;
	bool add = true;
	size_t i, at;

	trailers_parse(msg, len, &t);
	for (i = 0; i < t.n; i++)
		if (same_trailer(&t.t[i], line))
			add = false;
	sb_reset(out);
	if (!add) {
		sb_add(out, msg, len);
		trailers_release(&t);
		return false;
	}
	at = t.end;
	sb_add(out, msg, at);
	if (out->len && out->buf[out->len - 1] != '\n')
		sb_addch(out, '\n');
	/* a block of its own after a blank line */
	if (!t.n && !ends_blank(out))
		sb_addch(out, '\n');
	sb_addf(out, "%s\n", line);
	sb_add(out, msg + at, len - at);
	trailers_release(&t);
	return true;
}

bool trailers_add_pair(const char *msg, size_t len, const char *first,
		       const char *second, struct strbuf *out)
{
	struct strbuf tmp = STRBUF_INIT;
	struct trailers t;
	size_t i;

	trailers_parse(msg, len, &t);
	for (i = 0; i < t.n && !same_trailer(&t.t[i], first); i++)
		;
	if (i < t.n) {
		trailers_release(&t);
		sb_reset(out);
		sb_add(out, msg, len);
		return false;
	}
	for (i = 0; i < t.n && !same_trailer(&t.t[i], second); i++)
		;
	if (i < t.n) {
		sb_reset(out);
		sb_add(out, msg, t.t[i].at);
		sb_addf(out, "%s\n", first);
		sb_add(out, msg + t.t[i].at, len - t.t[i].at);
		trailers_release(&t);
		return true;
	}
	trailers_release(&t);
	trailers_add(msg, len, first, &tmp);
	trailers_add(tmp.buf, tmp.len, second, out);
	sb_release(&tmp);
	return true;
}

/* Whether trailer x has token tok (any case). */
static bool is_token(const struct trailer *x, const char *tok)
{
	return x->token && !strcasecmp(x->token, tok);
}

/* The rank of trailer x in order, that of * for a token not named. */
static long rank_of(const struct trailer *x, const char *order)
{
	long k = 0, star = -1;
	const char *p = order;

	if (!x->token)
		return -1; /* text first */
	while (*p) {
		size_t n = strcspn(p, ",");

		while (n && p[n - 1] == ' ')
			n--;
		if (n == 1 && *p == '*')
			star = k;
		else if (strlen(x->token) == n && !strncasecmp(x->token, p, n))
			return k;
		p += strcspn(p, ",");
		p += *p == ',';
		while (*p == ' ')
			p++;
		k++;
	}
	return star >= 0 ? star : k;
}

/* One trailer of the tidied block: its raw text, or a line made up. */
struct tidy_item {
	const struct trailer *t;
	char *made; /* a Signed-off-by added after its Co-developed-by */
	long rank;
	size_t seq;
};

static int by_rank(const void *a, const void *b)
{
	const struct tidy_item *x = a, *y = b;

	if (x->rank != y->rank)
		return x->rank < y->rank ? -1 : 1;
	return x->seq < y->seq ? -1 : x->seq > y->seq;
}

/* Whether trailer i repeats one before it. */
static bool repeats(const struct trailers *t, size_t i)
{
	size_t j;

	for (j = 0; j < i; j++)
		if (t->t[j].token && t->t[i].token &&
		    !strcasecmp(t->t[j].token, t->t[i].token) &&
		    !strcmp(t->t[j].value, t->t[i].value))
			return true;
	return false;
}

/* Whether trailer i goes elsewhere: a repeat, me, or a Change-Id. */
static bool set_aside(const struct trailers *t, size_t i, const char *me)
{
	return is_token(&t->t[i], "Change-Id") ||
	       (me && same_trailer(&t->t[i], me)) || repeats(t, i);
}

/*
 * The index of the first Signed-off-by of the person of Co-developed-by
 * c, not yet used, or t->n.
 */
static size_t sob_of(const struct trailers *t, const struct trailer *c,
		     const bool *used)
{
	size_t j;

	for (j = 0; j < t->n; j++)
		if (!used[j] && is_token(&t->t[j], "Signed-off-by") &&
		    !strcmp(t->t[j].value, c->value))
			return j;
	return t->n;
}

static void add_item(struct strbuf *out, const char *msg,
		     const struct tidy_item *it)
{
	if (it->made) {
		sb_addf(out, "%s\n", it->made);
		return;
	}
	sb_add(out, msg + it->t->at, it->t->len);
	if (!it->t->len || msg[it->t->at + it->t->len - 1] != '\n')
		sb_addch(out, '\n');
}

bool trailers_tidy(const char *msg, size_t len, const char *me,
		   const char *order, struct strbuf *out)
{
	struct tidy_item *it;
	size_t i, j, n = 0;
	struct trailers t;
	bool *used, any;

	trailers_parse(msg, len, &t);
	any = t.n > 0;
	sb_reset(out);
	it = xcalloc(2 * t.n + 1, sizeof(*it));
	used = xcalloc(t.n + 1, sizeof(*used));
	for (i = 0; i < t.n; i++)
		used[i] = set_aside(&t, i, me);
	for (i = 0; i < t.n; i++) {
		if (used[i])
			continue;
		used[i] = true;
		it[n].t = &t.t[i];
		it[n].rank = rank_of(&t.t[i], order ? order : TRAILER_ORDER);
		it[n].seq = n;
		n++;
		if (!is_token(&t.t[i], "Co-developed-by"))
			continue;
		/* its Signed-off-by right after it, in its rank */
		j = sob_of(&t, &t.t[i], used);
		if (j < t.n) {
			used[j] = true;
		} else {
			struct strbuf m = STRBUF_INIT;

			sb_addf(&m, "Signed-off-by: %s", t.t[i].value);
			it[n].made = sb_detach(&m);
		}
		it[n].t = j < t.n ? &t.t[j] : NULL;
		it[n].rank = it[n - 1].rank;
		it[n].seq = n;
		n++;
	}
	qsort(it, n, sizeof(*it), by_rank);
	sb_add(out, msg, t.start);
	for (i = 0; i < n; i++)
		add_item(out, msg, &it[i]);
	for (i = 0; me && i < t.n; i++)
		if (same_trailer(&t.t[i], me)) {
			sb_addf(out, "%s\n", me);
			break;
		}
	/* the first Change-Id, a hook's new one after it goes */
	for (i = 0; i < t.n; i++)
		if (is_token(&t.t[i], "Change-Id")) {
			add_item(out, msg,
				 &(struct tidy_item){ &t.t[i], NULL, 0, 0 });
			break;
		}
	sb_add(out, msg + t.end, len - t.end);
	for (i = 0; i < n; i++)
		free(it[i].made);
	free(it);
	free(used);
	trailers_release(&t);
	if (!any || (out->len == len && !memcmp(out->buf, msg, len))) {
		sb_reset(out);
		sb_add(out, msg, len);
		return false;
	}
	return true;
}

/* Whether the line p (len bytes, no newline) is a Gerrit Change-Id. */
static bool change_id_line(const char *p, size_t len)
{
	size_t i, k = sizeof("Change-Id: I") - 1;

	if (len != k + 40 || strncasecmp(p, "Change-Id: I", k))
		return false;
	for (i = k; i < len; i++)
		if (!isxdigit((unsigned char)p[i]))
			return false;
	return true;
}

bool trailers_change_id(const char *msg, size_t len, struct strbuf *id)
{
	struct trailers t;
	size_t i;

	sb_reset(id);
	trailers_parse(msg, len, &t);
	for (i = 0; i < t.n && !id->len; i++)
		if (is_token(&t.t[i], "Change-Id"))
			sb_adds(id, t.t[i].value);
	trailers_release(&t);
	return id->len > 0;
}

void message_keep_change_id(const char *msg, const char *id, struct strbuf *out)
{
	struct strbuf kept = STRBUF_INIT, line = STRBUF_INIT;
	const char *p, *e;

	sb_reset(out);
	if (!id || !*id) {
		sb_adds(out, msg);
		return;
	}
	/* every Change-Id line goes, a paragraph left empty with it */
	for (p = msg; *p; p = *e ? e + 1 : e) {
		e = p + strcspn(p, "\n");
		if (!change_id_line(p, (size_t)(e - p)))
			sb_add(&kept, p, (size_t)(e - p) + (*e ? 1 : 0));
	}
	message_cleanup(sb_str(&kept), 0, &line);
	sb_reset(&kept);
	sb_addf(&kept, "Change-Id: %s", id);
	trailers_add(line.buf, line.len, kept.buf, out);
	sb_release(&kept);
	sb_release(&line);
}

/* The items of a %(trailers:unfold,separator=%x1e) block as trailers. */
static void block_items(const char *block, struct trailers *t)
{
	const char *p = block, *e;

	memset(t, 0, sizeof(*t));
	while (*p) {
		e = strchr(p, '\x1e');
		if (!e)
			e = p + strlen(p);
		if (e > p)
			push_line(t, p, e, true, 0);
		p = *e ? e + 1 : e;
	}
}

unsigned trailers_shown(unsigned bad, bool signs)
{
	return signs ? bad : bad & ~(unsigned)TR_NO_SIGNOFF;
}

const char *trailers_what(unsigned bad)
{
	return bad & TR_CHANGE_IDS ? "two Change-Ids (tidying keeps the "
				     "first)" :
	       bad & TR_NO_SIGNOFF ? "no Signed-off-by of yours" :
	       bad & TR_CODEV	   ? "Co-developed-by without its "
				     "Signed-off-by after it" :
	       bad & TR_DUPLICATE  ? "a trailer twice" :
	       bad & TR_TEXT	   ? "text in the trailer block" :
				     "";
}

unsigned trailers_problems(const char *block, const char *me)
{
	unsigned bad = me ? TR_NO_SIGNOFF : 0;
	size_t i, j, ids = 0;
	struct trailers t;

	block_items(block, &t);
	for (i = 0; i < t.n; i++) {
		const struct trailer *x = &t.t[i];

		if (!x->token) {
			bad |= TR_TEXT;
			continue;
		}
		if (me && same_trailer(x, me))
			bad &= ~(unsigned)TR_NO_SIGNOFF;
		if (is_token(x, "Change-Id") && !repeats(&t, i) && ++ids > 1)
			bad |= TR_CHANGE_IDS;
		for (j = 0; j < i; j++)
			if (t.t[j].token &&
			    !strcasecmp(t.t[j].token, x->token) &&
			    !strcmp(t.t[j].value, x->value))
				bad |= TR_DUPLICATE;
		if (!strcasecmp(x->token, "Co-developed-by") &&
		    (i + 1 == t.n || !t.t[i + 1].token ||
		     strcasecmp(t.t[i + 1].token, "Signed-off-by") ||
		     strcmp(t.t[i + 1].value, x->value)))
			bad |= TR_CODEV;
	}
	trailers_release(&t);
	return bad;
}
