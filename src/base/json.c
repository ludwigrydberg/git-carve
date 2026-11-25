// SPDX-License-Identifier: MIT
/*
 * JSON as the editor protocol needs it: strings and fields written into a
 * strbuf, and a request read, an object of strings, lists of strings and
 * flags.
 */
#include "base/json.h"

#include <stdlib.h>
#include <string.h>

/* The length of a valid UTF-8 sequence at s, or 0. */
static size_t utf8_len(const unsigned char *s, size_t left)
{
	size_t n, i;

	if (s[0] < 0xc2 || s[0] > 0xf4)
		return 0;
	n = s[0] < 0xe0 ? 2 : s[0] < 0xf0 ? 3 : 4;
	if (n > left)
		return 0;
	for (i = 1; i < n; i++)
		if ((s[i] & 0xc0) != 0x80)
			return 0;
	return n;
}

void json_add_str(struct strbuf *out, const char *s, size_t len)
{
	const unsigned char *p = (const unsigned char *)s;
	size_t i = 0, n;

	sb_addch(out, '"');
	while (i < len) {
		unsigned char c = p[i];

		if (c == '"' || c == '\\') {
			sb_addch(out, '\\');
			sb_addch(out, (char)c);
		} else if (c == '\n') {
			sb_adds(out, "\\n");
		} else if (c == '\t') {
			sb_adds(out, "\\t");
		} else if (c < 0x20 || c == 0x7f) {
			sb_addf(out, "\\u%04x", c);
		} else if (c < 0x80) {
			sb_addch(out, (char)c);
		} else if ((n = utf8_len(p + i, len - i))) {
			sb_add(out, s + i, n);
			i += n;
			continue;
		} else {
			sb_adds(out, "\\ufffd");
		}
		i++;
	}
	sb_addch(out, '"');
}

void json_add_field(struct strbuf *out, const char *key, const char *s,
		    size_t len)
{
	sb_addf(out, ",\"%s\":", key);
	json_add_str(out, s, len);
}

static void put_utf8(struct strbuf *sb, unsigned long cp)
{
	if (cp < 0x80) {
		sb_addch(sb, (char)cp);
	} else if (cp < 0x800) {
		sb_addch(sb, (char)(0xc0 | cp >> 6));
		sb_addch(sb, (char)(0x80 | (cp & 0x3f)));
	} else if (cp < 0x10000) {
		sb_addch(sb, (char)(0xe0 | cp >> 12));
		sb_addch(sb, (char)(0x80 | (cp >> 6 & 0x3f)));
		sb_addch(sb, (char)(0x80 | (cp & 0x3f)));
	} else {
		sb_addch(sb, (char)(0xf0 | cp >> 18));
		sb_addch(sb, (char)(0x80 | (cp >> 12 & 0x3f)));
		sb_addch(sb, (char)(0x80 | (cp >> 6 & 0x3f)));
		sb_addch(sb, (char)(0x80 | (cp & 0x3f)));
	}
}

static int hex4(const char *p, unsigned long *v)
{
	int i;

	*v = 0;
	for (i = 0; i < 4; i++) {
		int c = (unsigned char)p[i];

		*v <<= 4;
		if (c >= '0' && c <= '9')
			*v |= (unsigned long)(c - '0');
		else if (c >= 'a' && c <= 'f')
			*v |= (unsigned long)(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F')
			*v |= (unsigned long)(c - 'A' + 10);
		else
			return -1;
	}
	return 0;
}

/* The JSON string at *p into out, *p after it. Returns -1 if it is none. */
static int read_str(const char **p, struct strbuf *out)
{
	unsigned long cp, lo;
	const char *s = *p;

	if (*s++ != '"')
		return -1;
	while (*s && *s != '"') {
		if (*s != '\\') {
			sb_addch(out, *s++);
			continue;
		}
		s++;
		switch (*s) {
		case '"':
		case '\\':
		case '/':
			sb_addch(out, *s);
			break;
		case 'b':
			sb_addch(out, '\b');
			break;
		case 'f':
			sb_addch(out, '\f');
			break;
		case 'n':
			sb_addch(out, '\n');
			break;
		case 'r':
			sb_addch(out, '\r');
			break;
		case 't':
			sb_addch(out, '\t');
			break;
		case 'u':
			if (hex4(s + 1, &cp))
				return -1;
			s += 4;
			/* a surrogate pair is one code point */
			if (cp >= 0xd800 && cp < 0xdc00 && s[1] == '\\' &&
			    s[2] == 'u' && !hex4(s + 3, &lo) && lo >= 0xdc00 &&
			    lo < 0xe000) {
				cp = 0x10000 + ((cp - 0xd800) << 10) +
				     (lo - 0xdc00);
				s += 6;
			}
			put_utf8(out, cp);
			break;
		default:
			return -1;
		}
		s++;
	}
	if (*s != '"')
		return -1;
	*p = s + 1;
	return 0;
}

static void skip_ws(const char **p)
{
	while (**p == ' ' || **p == '\t' || **p == '\r' || **p == '\n')
		(*p)++;
}

/* A string, an array of strings, true or false, a number or null at *p. */
static int read_value(const char **p, struct json_field *f)
{
	struct strbuf s = STRBUF_INIT;
	const char *q = *p;

	if (*q == '"') {
		if (read_str(&q, &s))
			goto bad;
		f->str = sb_detach(&s);
	} else if (*q == '[') {
		q++;
		skip_ws(&q);
		f->is_list = true;
		while (*q != ']') {
			sb_reset(&s);
			if (read_str(&q, &s))
				goto bad;
			argv_push(&f->list, sb_str(&s));
			skip_ws(&q);
			if (*q == ',') {
				q++;
				skip_ws(&q);
			} else if (*q != ']') {
				goto bad;
			}
		}
		q++;
	} else if (!strncmp(q, "true", 4) || !strncmp(q, "false", 5)) {
		f->str = xstrdup(*q == 't' ? "true" : "false");
		q += *q == 't' ? 4 : 5;
	} else if (!strncmp(q, "null", 4)) {
		q += 4;
	} else if (*q == '-' || (*q >= '0' && *q <= '9')) {
		const char *n = q++;

		while (*q >= '0' && *q <= '9')
			q++;
		f->str = xstrndup(n, (size_t)(q - n));
	} else {
		goto bad;
	}
	sb_release(&s);
	*p = q;
	return 0;
bad:
	sb_release(&s);
	return -1;
}

int json_read_object(const char *line, struct json_obj *o)
{
	struct strbuf key = STRBUF_INIT;
	const char *p = line;

	memset(o, 0, sizeof(*o));
	skip_ws(&p);
	if (*p++ != '{')
		return -1;
	skip_ws(&p);
	while (*p != '}') {
		struct json_field *f;

		sb_reset(&key);
		if (read_str(&p, &key))
			goto bad;
		skip_ws(&p);
		if (*p++ != ':')
			goto bad;
		skip_ws(&p);
		o->f = xrealloc(o->f, (o->n + 1) * sizeof(*o->f));
		f = &o->f[o->n++];
		memset(f, 0, sizeof(*f));
		f->list = (struct argv)ARGV_INIT;
		f->key = sb_detach(&key);
		if (read_value(&p, f))
			goto bad;
		skip_ws(&p);
		if (*p == ',') {
			p++;
			skip_ws(&p);
		} else if (*p != '}') {
			goto bad;
		}
	}
	p++;
	skip_ws(&p);
	sb_release(&key);
	if (!*p)
		return 0;
	json_obj_release(o);
	return -1;
bad:
	sb_release(&key);
	json_obj_release(o);
	return -1;
}

void json_obj_release(struct json_obj *o)
{
	size_t i;

	for (i = 0; i < o->n; i++) {
		free(o->f[i].key);
		free(o->f[i].str);
		argv_clear(&o->f[i].list);
	}
	free(o->f);
	memset(o, 0, sizeof(*o));
}

static const struct json_field *find_field(const struct json_obj *o,
					   const char *key)
{
	size_t i;

	for (i = 0; i < o->n; i++)
		if (!strcmp(o->f[i].key, key))
			return &o->f[i];
	return NULL;
}

const char *json_get(const struct json_obj *o, const char *key)
{
	const struct json_field *f = find_field(o, key);

	return f && !f->is_list ? f->str : NULL;
}

bool json_get_bool(const struct json_obj *o, const char *key)
{
	const char *v = json_get(o, key);

	return v && !strcmp(v, "true");
}

const struct argv *json_get_list(const struct json_obj *o, const char *key)
{
	const struct json_field *f = find_field(o, key);

	return f && f->is_list ? &f->list : NULL;
}
