// SPDX-License-Identifier: MIT
/*
 * The parsers of what comes from outside, fed mutated input: the diff
 * parser (git's output), the JSON of the editor protocol and the values
 * of the config. None may crash, and what they accept must hold
 * together. FUZZ_SEED (1) and FUZZ_ITERS (300, ten inputs each) as in
 * tests/fuzz.
 */
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "base/config.h"
#include "base/json.h"
#include "change/patch.h"
#include "change/subst.h"
#include "ops/ask.h"
#include "read/diff.h"
#include "unit.h"

static unsigned long long rng_state;

static unsigned long rnd(unsigned long n)
{
	rng_state ^= rng_state << 13;
	rng_state ^= rng_state >> 7;
	rng_state ^= rng_state << 17;
	return n ? (unsigned long)(rng_state % n) : 0;
}

static long env_num(const char *name, long def)
{
	const char *v = getenv(name);
	char *e;
	long n;

	if (!v)
		return def;
	n = strtol(v, &e, 10);
	return e != v && !*e && n > 0 ? n : def;
}

/* The start of line i of s, or its end. */
static size_t line_at(const struct strbuf *s, size_t i)
{
	size_t at = 0;

	while (i-- && at < s->len) {
		const char *nl = memchr(s->buf + at, '\n', s->len - at);

		at = nl ? (size_t)(nl - s->buf) + 1 : s->len;
	}
	return at;
}

static size_t lines_of(const struct strbuf *s)
{
	size_t n = 0, i;

	for (i = 0; i < s->len; i++)
		n += s->buf[i] == '\n';
	return n + 1;
}

/* One random change of s: a byte, a line gone, twice, new, or the end. */
static void mutate(struct strbuf *s, const char *bytes, const char *const *pool,
		   size_t npool)
{
	struct strbuf out = STRBUF_INIT;
	size_t a, b, i, n = lines_of(s);

	switch (rnd(5)) {
	case 0:
		if (s->len)
			s->buf[rnd(s->len)] = bytes[rnd(strlen(bytes))];
		return;
	case 1:
		i = rnd(n);
		a = line_at(s, i);
		b = line_at(s, i + 1);
		if (b > a) {
			memmove(s->buf + a, s->buf + b, s->len - b);
			sb_setlen(s, s->len - (b - a));
		}
		return;
	case 2:
		a = line_at(s, rnd(n));
		b = a;
		while (b < s->len && s->buf[b] != '\n')
			b++;
		if (b < s->len)
			b++;
		sb_add(&out, s->buf, b);
		sb_add(&out, s->buf + a, s->len - a);
		break;
	case 3:
		a = line_at(s, rnd(n));
		sb_add(&out, s->buf, a);
		sb_adds(&out, pool[rnd(npool)]);
		sb_addch(&out, '\n');
		sb_add(&out, s->buf + a, s->len - a);
		break;
	default:
		sb_setlen(s, rnd(s->len + 1));
		return;
	}
	sb_release(s);
	*s = out;
}

/* --- the diff parser ------------------------------------------------- */

static const char *const diff_pool[] = {
	"@@ -1 +1 @@",
	"@@ -0,0 +1,2 @@",
	"@@ -3,2 +3,0 @@ f()",
	"\\ No newline at end of file",
	"+x",
	"-x",
	" x",
	"",
	"diff --git a/x b/x",
	"new file mode 100644",
	"deleted file mode 100755",
	"old mode 100644",
	"new mode 100755",
	"--- /dev/null",
	"+++ b/x",
	"rename from x",
	"rename to y",
	"Binary files a/x and b/x differ",
	"index 0000000..1111111 100644",
};

/* A hunk's lines are as many as its header says, numbered on from it. */
static void check_hunks(const struct fdiff *fd)
{
	size_t h, i;

	for (h = 0; h < fd->nhunks; h++) {
		const struct hunk *hk = &fd->hunks[h];
		int o = 0, n = 0;

		for (i = 0; i < hk->nlines; i++) {
			const struct dline *d = &hk->lines[i];

			if (d->op != '+') {
				CHECK_INT(d->old_no, hk->old_start + o);
				o++;
			}
			if (d->op != '-') {
				CHECK_INT(d->new_no, hk->new_start + n);
				n++;
			}
		}
		CHECK_INT(o, hk->old_count);
		CHECK_INT(n, hk->new_count);
	}
}

/* A patch of a random selection, both ways, is a diff again. */
static void check_patches(struct fdiff *fd)
{
	struct strbuf patch = STRBUF_INIT, err = STRBUF_INIT;
	struct fdiff *back;
	size_t h, i, nb;
	const char *why;
	int dir, nh;

	if (!fdiff_line_ops(fd, &why))
		return;
	for (h = 0; h < fd->nhunks; h++)
		for (i = 0; i < fd->hunks[h].nlines; i++)
			fd->hunks[h].lines[i].sel = rnd(2);
	for (dir = 0; dir < 2; dir++) {
		sb_reset(&patch);
		sb_reset(&err);
		nh = build_patch(fd, dir ? PATCH_UNSTAGE : PATCH_STAGE, &patch,
				 &err);
		/* refused, as a diff without a file name, says why */
		CHECK(nh >= 0 || err.len);
		if (nh <= 0)
			continue;
		back = NULL;
		CHECK_INT(diff_parse(patch.buf, patch.len, &back, &nb, &err),
			  0);
		if (unit_failures)
			fprintf(stderr, "patch:\n%s\nerr: %s\n", patch.buf,
				sb_str(&err));
		if (back)
			fdiff_free_array(back, nb);
	}
	sb_release(&patch);
	sb_release(&err);
}

static void fuzz_diff(long iters)
{
	struct strbuf seeds[64], in = STRBUF_INIT, err = STRBUF_INIT;
	const char *dir = getenv("UNIT_DATA");
	size_t nseeds = 0, nfd, i;
	struct dirent *de;
	struct fdiff *fd;
	long it;
	DIR *d;
	int k;

	if (!dir)
		dir = "tests/unit/data";
	d = opendir(dir);
	CHECK(d != NULL);
	while (d && (de = readdir(d)) && nseeds < 64) {
		struct strbuf path = STRBUF_INIT;
		size_t l = strlen(de->d_name);

		if (l < 6 || strcmp(de->d_name + l - 5, ".diff"))
			continue;
		sb_addf(&path, "%s/%s", dir, de->d_name);
		seeds[nseeds] = (struct strbuf)STRBUF_INIT;
		if (!read_file(path.buf, &seeds[nseeds]))
			nseeds++;
		sb_release(&path);
	}
	if (d)
		closedir(d);
	CHECK(nseeds > 10);
	for (it = 0; it < iters && nseeds; it++) {
		const struct strbuf *s = &seeds[rnd(nseeds)];

		sb_reset(&in);
		sb_add(&in, s->buf, s->len);
		for (k = 1 + (int)rnd(4); k > 0; k--)
			mutate(&in, " +-@\\\n,0123456789ab\t", diff_pool,
			       sizeof(diff_pool) / sizeof(*diff_pool));
		fd = NULL;
		sb_reset(&err);
		if (diff_parse(in.buf, in.len, &fd, &nfd, &err)) {
			CHECK(err.len > 0);
			continue;
		}
		for (i = 0; i < nfd; i++) {
			check_hunks(&fd[i]);
			check_patches(&fd[i]);
		}
		fdiff_free_array(fd, nfd);
		if (unit_failures) {
			fprintf(stderr, "input:\n%s\n", in.buf);
			break;
		}
	}
	for (i = 0; i < nseeds; i++)
		sb_release(&seeds[i]);
	sb_release(&in);
	sb_release(&err);
}

/* --- the JSON of the editor protocol ----------------------------------- */

static const char *const json_seeds[] = {
	"{\"op\":\"stage\",\"path\":\"a.c\",\"sel\":\"n1-3\",\"id\":7}",
	("{\"op\":\"x\",\"paths\":[\"a\",\"b\\\"c\",\"\"],\"flag\":true,"
	 "\"z\":null}"),
	"{\"msg\":\"line\\none\\t\\u00e9\\ud83d\\ude00\\\\\",\"n\":-12.5}",
	"{}",
	"{\"a\":[],\"b\":false}",
};

static const char *const json_pool[] = { "{", "}", "[", "]", "\"", ",", ":" };

/* o written out as a request line again. */
static void json_write(const struct json_obj *o, struct strbuf *out)
{
	size_t i, j;

	sb_reset(out);
	sb_adds(out, "{\"_\":\"\"");
	for (i = 0; i < o->n; i++) {
		const struct json_field *f = &o->f[i];

		if (!strcmp(f->key, "_"))
			continue;
		/* json_add_field takes our own keys, these may need escapes */
		if (!f->is_list && !f->str)
			continue;
		sb_addch(out, ',');
		json_add_str(out, f->key, strlen(f->key));
		sb_addch(out, ':');
		if (!f->is_list) {
			json_add_str(out, f->str, strlen(f->str));
			continue;
		}
		sb_addch(out, '[');
		for (j = 0; j < f->list.n; j++) {
			if (j)
				sb_addch(out, ',');
			json_add_str(out, f->list.v[j], strlen(f->list.v[j]));
		}
		sb_addch(out, ']');
	}
	sb_addch(out, '}');
}

static void fuzz_json(long iters)
{
	struct strbuf in = STRBUF_INIT, once = STRBUF_INIT, twice = STRBUF_INIT;
	struct json_obj o, p;
	size_t i;
	long it;
	int k;

	for (it = 0; it < iters; it++) {
		sb_reset(&in);
		sb_adds(&in, json_seeds[rnd(sizeof(json_seeds) /
					    sizeof(*json_seeds))]);
		for (k = 1 + (int)rnd(3); k > 0; k--)
			mutate(&in, "{}[]\":,\\ un0trfl1e\xc3\xff", json_pool,
			       sizeof(json_pool) / sizeof(*json_pool));
		/* the request is one line */
		for (i = 0; i < in.len; i++)
			if (in.buf[i] == '\n')
				in.buf[i] = ' ';
		if (json_read_object(in.buf, &o)) {
			CHECK_INT((int)o.n, 0);
			continue;
		}
		for (i = 0; i < o.n; i++)
			CHECK(o.f[i].key != NULL);
		/*
		 * What it read writes as a request that reads the same. A
		 * byte that is no UTF-8 goes out as \ufffd and comes back as
		 * U+FFFD itself, so from the second time on.
		 */
		json_write(&o, &once);
		CHECK_INT(json_read_object(once.buf, &p), 0);
		json_write(&p, &once);
		json_obj_release(&p);
		CHECK_INT(json_read_object(once.buf, &p), 0);
		json_write(&p, &twice);
		CHECK_STR(twice.buf, once.buf);
		json_obj_release(&p);
		json_obj_release(&o);
		if (unit_failures) {
			fprintf(stderr, "input: %s\n", in.buf);
			break;
		}
	}
	sb_release(&in);
	sb_release(&once);
	sb_release(&twice);
}

/* --- the values of the config ------------------------------------------ */

/* git's reading of an integer with a unit, overflow refused. */
static int want_int(const char *v, long *out)
{
	long n, unit = 1;
	char *e;

	if (!*v)
		return -1;
	errno = 0;
	n = strtol(v, &e, 10);
	if (e == v || errno == ERANGE)
		return -1;
	if (*e == 'k' || *e == 'K')
		unit = 1024;
	else if (*e == 'm' || *e == 'M')
		unit = 1024L * 1024;
	else if (*e == 'g' || *e == 'G')
		unit = 1024L * 1024 * 1024;
	if (unit > 1)
		e++;
	if (*e || n > LONG_MAX / unit || n < LONG_MIN / unit)
		return -1;
	*out = n * unit;
	return 0;
}

static int want_bool(const char *v)
{
	static const char *const words[] = { "true", "yes", "on", "false",
					     "no",   "off", "" };
	size_t i;
	char *e;
	long n;

	for (i = 0; i < sizeof(words) / sizeof(*words); i++)
		if (!strcasecmp(v, words[i]))
			return i < 3;
	n = strtol(v, &e, 10);
	return e != v && !*e ? n != 0 : -1;
}

static void fuzz_config(long iters)
{
	static const char bytes[] = "0123456789kKmMgG-+ xtrueyesnoffTRUE";
	long it, got, want;
	size_t len, i;
	char v[32];
	int rc;

	for (it = 0; it < iters; it++) {
		len = rnd(sizeof(v) - 1);
		for (i = 0; i < len; i++)
			v[i] = bytes[rnd(sizeof(bytes) - 1)];
		v[len] = '\0';
		got = want = 0;
		rc = want_int(v, &want);
		CHECK_INT(parse_config_int(v, &got), rc);
		if (!rc)
			CHECK_INT(got, want);
		CHECK_INT(parse_config_bool(v), want_bool(v));
		if (unit_failures) {
			fprintf(stderr, "value: '%s'\n", v);
			break;
		}
	}
}

static void test_fuzz(void)
{
	long iters = env_num("FUZZ_ITERS", 300) * 10;

	rng_state =
		(unsigned long long)env_num("FUZZ_SEED", 1) * 2654435761ULL + 1;
	fuzz_diff(iters);
	fuzz_json(iters);
	fuzz_config(iters);
}

/* Values the random ones may not reach. */
static void test_config_edges(void)
{
	long n = 0;

	CHECK_INT(parse_config_int("9999999999999999g", &n), -1);
	CHECK_INT(parse_config_int("99999999999999999999", &n), -1);
	CHECK_INT(parse_config_int("-9999999999999999k", &n), -1);
	CHECK_INT(parse_config_int("8388607g", &n), 0);
	CHECK_INT(n, 8388607L * 1024 * 1024 * 1024);
}

/* subst's line ranges: ints from 1, a range not backwards. */
static int ranges(const char *spec, int *from, int *to)
{
	struct strbuf err = STRBUF_INIT;
	struct line_range *v = NULL;
	size_t n = 0;
	int rc;

	rc = subst_ranges(spec, &v, &n, &err);
	if (!rc && n) {
		*from = v[n - 1].from;
		*to = v[n - 1].to;
	}
	CHECK(rc ? err.len > 0 : n > 0);
	free(v);
	sb_release(&err);
	return rc;
}

static void test_range_edges(void)
{
	int a = 0, b = 0;

	CHECK_INT(ranges("n1-2147483647", &a, &b), 0);
	CHECK_INT(b, 2147483647);
	CHECK_INT(ranges("n7", &a, &b), 0);
	CHECK_INT(a, 7);
	CHECK_INT(b, 7);
	CHECK(ranges("n2147483648", &a, &b) != 0);
	CHECK(ranges("n99999999999999999999", &a, &b) != 0);
	CHECK(ranges("n0", &a, &b) != 0);
	CHECK(ranges("n-1", &a, &b) != 0);
	CHECK(ranges("n3-2", &a, &b) != 0);
	CHECK(ranges("n1-", &a, &b) != 0);
	CHECK(ranges("n 1", &a, &b) != 0);
	CHECK(ranges("n1x", &a, &b) != 0);
	CHECK(ranges("", &a, &b) != 0);
	/* the count of a question: a backwards range is one line */
	CHECK_INT((int)sel_lines("n1-3,o5"), 4);
	CHECK_INT((int)sel_lines("n5-2"), 1);
	CHECK_INT((int)sel_lines("n99999999999999999999"), 0);
	CHECK(sel_lines("n1-9223372036854775807") ==
	      (size_t)9223372036854775807LL);
	CHECK_INT((int)sel_lines(""), 0);
}

int main(void)
{
	RUN(test_fuzz);
	RUN(test_config_edges);
	RUN(test_range_edges);
	return unit_done("test_parsefuzz");
}
