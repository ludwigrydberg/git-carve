// SPDX-License-Identifier: MIT
#include "base/config.h"
#include "base/gitver.h"
#include "base/spawn.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/*
 * git config -z --list, read when a value is first asked, and the git var
 * answers kept with the configuration they come from
 */
struct config_cache {
	bool loaded;
	char **key, **val; /* a NULL value is a key without "=" */
	bool *warned;	   /* repo_config_range said it is out of range */
	size_t n;
	char *editor, *committer;
};

static void config_release(struct repo *r);

static struct config_cache *cache(struct repo *r)
{
	if (!r->cfg) {
		r->cfg = xcalloc(1, sizeof(*r->cfg));
		repo_on_release(r, config_release);
	}
	return r->cfg;
}

/* The editor git would use, from git var GIT_EDITOR asked once. */
static char *git_editor(struct repo *r)
{
	struct config_cache *c = cache(r);

	if (!c->editor) {
		char *e = git_line(r, "var", "GIT_EDITOR", NULL);

		c->editor = e ? e : xstrdup("vi");
	}
	return xstrdup(c->editor);
}

static char *repo_committer(struct repo *r)
{
	struct config_cache *c = cache(r);

	if (!c->committer) {
		/* "Name <email> <time> <tz>": the time is not kept */
		char *id = git_line(r, "var", "GIT_COMMITTER_IDENT", NULL);
		char *gt = id ? strrchr(id, '>') : NULL;

		if (!gt) {
			free(id);
			return NULL;
		}
		gt[1] = '\0';
		c->committer = id;
	}
	return xstrdup(c->committer);
}

/*
 * What git strips from both ends of a name or an email (ident.c), a "."
 * too before git 2.42.
 */
static bool crud(unsigned char c, bool dot)
{
	return c <= 32 || strchr(",:;<>\"\\'", c) || (dot && c == '.');
}

static void add_without_crud(struct strbuf *sb, const char *s, bool dot)
{
	size_t n = strlen(s);

	while (n && crud((unsigned char)*s, dot)) {
		s++;
		n--;
	}
	while (n && crud((unsigned char)s[n - 1], dot))
		n--;
	sb_add(sb, s, n);
}

/* The first of an environment variable and configuration keys set. */
static const char *first_set(struct repo *r, const char *env, const char *key1,
			     const char *key2)
{
	const char *v = env ? getenv(env) : NULL;

	if (!v || !*v)
		v = repo_config(r, key1);
	if ((!v || !*v) && key2)
		v = repo_config(r, key2);
	return v && *v ? v : NULL;
}

char *repo_committer_set(struct repo *r)
{
	const char *name = first_set(r, "GIT_COMMITTER_NAME", "committer.name",
				     "user.name");
	const char *mail = first_set(r, "GIT_COMMITTER_EMAIL",
				     "committer.email", "user.email");
	struct strbuf sb = STRBUF_INIT;
	bool dot;

	if (!mail)
		mail = getenv("EMAIL");
	if (!name || !mail || !*mail)
		return NULL;
	dot = !git_can(r, GIT_IDENT_DOT);
	add_without_crud(&sb, name, dot);
	sb_adds(&sb, " <");
	add_without_crud(&sb, mail, dot);
	sb_addch(&sb, '>');
	return sb_detach(&sb);
}

char *repo_committer_cfg(struct repo *r)
{
	char *id = repo_committer_set(r);

	return id ? id : repo_committer(r);
}

int run_editor(struct repo *r, const char *file, int line)
{
	struct run_opts o = { .tty = true };
	struct strbuf script = STRBUF_INIT;
	char *ed = git_editor(r);
	const char *argv[] = { "sh", "-c", NULL, ed, file, NULL };
	int rc;

	/* as for git, the editor string is a shell snippet */
	if (line > 0)
		sb_addf(&script, "%s +%d \"$@\"", ed, line);
	else
		sb_addf(&script, "%s \"$@\"", ed);
	argv[2] = script.buf;
	rc = run_cmd(argv, &o, NULL, NULL);
	if (rc)
		repo_err(r, "editor '%s' failed (exit %d)", ed, rc);
	free(ed);
	sb_release(&script);
	return rc ? -1 : 0;
}

void repo_config_drop(struct repo *r)
{
	struct config_cache *c = r->cfg;
	size_t i;

	if (!c)
		return;
	free(c->editor);
	free(c->committer);
	for (i = 0; i < c->n; i++) {
		free(c->key[i]);
		free(c->val[i]);
	}
	free(c->key);
	free(c->val);
	free(c->warned);
	memset(c, 0, sizeof(*c));
}

static void config_release(struct repo *r)
{
	repo_config_drop(r);
	free(r->cfg);
	r->cfg = NULL;
}

/* The configuration of r, read now if it was not. */
static struct config_cache *config_load(struct repo *r)
{
	struct config_cache *c = cache(r);
	struct strbuf out = STRBUF_INIT;
	size_t alloc = 0, alloc2 = 0;
	const char *p, *end;

	if (c->loaded)
		return c;
	c->loaded = true;
	/* Nothing set at all is exit 0 too. A failure leaves it empty. */
	if (git_out(r, &out, CONFIG_ARGS, NULL)) {
		sb_reset(&r->err);
		sb_release(&out);
		return c;
	}
	/* "key\nvalue\0", or "key\0" for a key without a value */
	for (p = sb_str(&out), end = p + out.len; p < end; p += strlen(p) + 1) {
		const char *nl = strchr(p, '\n');

		ALLOC_GROW(c->key, c->n + 1, alloc);
		ALLOC_GROW(c->val, c->n + 1, alloc2);
		c->key[c->n] = nl ? xstrndup(p, (size_t)(nl - p)) : xstrdup(p);
		c->val[c->n++] = nl ? xstrdup(nl + 1) : NULL;
	}
	c->warned = xcalloc(c->n ? c->n : 1, sizeof(*c->warned));
	sb_release(&out);
	return c;
}

/* The index + 1 of key's last value in c, 0 if unset. */
static size_t config_find(const struct config_cache *c, const char *key)
{
	size_t i;

	for (i = c->n; i > 0; i--)
		if (!strcasecmp(c->key[i - 1], key))
			return i;
	return 0;
}

const char *repo_config(struct repo *r, const char *key)
{
	struct config_cache *c = config_load(r);
	size_t i = config_find(c, key);

	if (!i)
		return NULL;
	return c->val[i - 1] ? c->val[i - 1] : "";
}

/* parse_config_int of v, and v from min to max. Returns 0 or -1. */
static int config_range_value(const char *v, long min, long max, long *out)
{
	long n;

	if (parse_config_int(v, &n) || n < min || n > max)
		return -1;
	*out = n;
	return 0;
}

int parse_config_bool(const char *v)
{
	static const char *const no[] = { "false", "no", "off", "", NULL };
	static const char *const yes[] = { "true", "yes", "on", NULL };
	size_t i;
	char *e;
	long n;

	/* a key without "=" is true, and an empty "key =" is false */
	if (!v)
		return 1;
	for (i = 0; yes[i]; i++)
		if (!strcasecmp(v, yes[i]))
			return 1;
	for (i = 0; no[i]; i++)
		if (!strcasecmp(v, no[i]))
			return 0;
	n = strtol(v, &e, 10);
	if (e != v && !*e)
		return n != 0;
	return -1;
}

int parse_config_int(const char *v, long *out)
{
	long n, unit = 1;
	char *e;

	if (!v || !*v)
		return -1;
	errno = 0;
	n = strtol(v, &e, 10);
	if (e == v || errno == ERANGE)
		return -1;
	/* git's unit suffixes, and what does not fit is no number */
	switch (*e) {
	case 'k':
	case 'K':
		unit = 1024;
		break;
	case 'm':
	case 'M':
		unit = 1024L * 1024;
		break;
	case 'g':
	case 'G':
		unit = 1024L * 1024 * 1024;
		break;
	default:
		break;
	}
	if (unit > 1)
		e++;
	if (*e || n > LONG_MAX / unit || n < LONG_MIN / unit)
		return -1;
	*out = n * unit;
	return 0;
}

char *repo_config_dup(struct repo *r, const char *key)
{
	const char *v = repo_config(r, key);

	return v ? xstrdup(v) : NULL;
}

bool repo_config_bool(struct repo *r, const char *key, bool def)
{
	struct config_cache *c = config_load(r);
	size_t k = config_find(c, key);
	int b;

	b = k ? parse_config_bool(c->val[k - 1]) : -1;

	return b < 0 ? def : b;
}

long repo_config_range(struct repo *r, const char *key, long def, long min,
		       long max)
{
	struct config_cache *c = config_load(r);
	size_t i = config_find(c, key);
	const char *v;
	long n;

	if (!i)
		return def;
	v = c->val[i - 1];
	if (!config_range_value(v, min, max, &n))
		return n;
	/* once for each key, however often it is read */
	if (!c->warned[i - 1])
		repo_warn(r,
			  "warning: %s = %s is not a number from %ld to %ld: "
			  "%ld is used",
			  key, v ? v : "(no value)", min, max, def);
	c->warned[i - 1] = true;
	return def;
}

size_t repo_config_all(struct repo *r, const char *key, bool values_only,
		       struct strbuf *out)
{
	struct config_cache *c = config_load(r);
	size_t kl = strlen(key);
	size_t n = 0;
	bool prefix;
	size_t i;

	prefix = kl && key[kl - 1] == '.';

	for (i = 0; i < c->n; i++) {
		if (prefix ? strncasecmp(c->key[i], key, kl) :
			     strcasecmp(c->key[i], key))
			continue;
		if (values_only)
			sb_addf(out, "%s\n", c->val[i] ? c->val[i] : "");
		else if (c->val[i])
			sb_addf(out, "%s %s\n", c->key[i], c->val[i]);
		else
			sb_addf(out, "%s\n", c->key[i]);
		n++;
	}
	return n;
}
