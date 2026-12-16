// SPDX-License-Identifier: MIT
/*
 * The trailer block of a message (shared/trailers.c): cases of its own, and
 * random messages read and signed off as git interpret-trailers does. And
 * what the trailer menu takes as a person (ops/trailer.c).
 */
#include "base/spawn.h"
#include "ops/trailer.h"
#include "shared/trailers.h"
#include "unit.h"

#include <stdlib.h>

#define ME "Signed-off-by: T <t@t>"

/* The trailers of msg as "token: value" lines, as --parse prints them. */
static char *parsed(const char *msg)
{
	struct strbuf sb = STRBUF_INIT;
	struct trailers t;
	size_t i;

	trailers_parse(msg, strlen(msg), &t);
	for (i = 0; i < t.n; i++)
		if (t.t[i].token)
			sb_addf(&sb, "%s: %s\n", t.t[i].token, t.t[i].value);
	trailers_release(&t);
	sb_adds(&sb, "");
	return sb_detach(&sb);
}

static const char *no_config[] = { "GIT_CONFIG_NOSYSTEM=1",
				   "GIT_CONFIG_GLOBAL=/dev/null", NULL };

/* git interpret-trailers with args on msg, without any configuration. */
static char *git_trailers(const char *msg, const char *const *args)
{
	struct strbuf out = STRBUF_INIT, line = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	struct run_opts o = { 0 };
	size_t i;

	o.in = msg;
	o.inlen = strlen(msg);
	o.env = no_config;
	argv_push(&a, "interpret-trailers");
	for (i = 0; args[i]; i++)
		argv_push(&a, args[i]);
	if (run_git(&a, &o, &out, NULL))
		fprintf(stderr, "git interpret-trailers failed\n");
	argv_clear(&a);
	sb_release(&line);
	sb_adds(&out, "");
	return sb_detach(&out);
}

/* --parse prints "Token: " for an empty value, we "Token:" then too */
static void rtrim_lines(char *s)
{
	char *r = s, *w = s;

	for (; *r; r++) {
		if (*r == '\n')
			while (w > s && w[-1] == ' ')
				w--;
		*w++ = *r;
	}
	*w = '\0';
}

static void check_parse(const char *msg)
{
	static const char *const args[] = { "--parse", NULL };
	char *got = parsed(msg), *want = git_trailers(msg, args);

	rtrim_lines(got);
	rtrim_lines(want);
	unit_checks++;
	if (strcmp(got, want)) {
		unit_failures++;
		fprintf(stderr, "--- message:\n%s--- got:\n%s--- git:\n%s---\n",
			msg, got, want);
	}
	free(got);
	free(want);
}

static void check_add(const char *msg)
{
	static const char *const args[] = { "--if-exists", "addIfDifferent",
					    "--trailer", ME, NULL };
	struct strbuf got = STRBUF_INIT, ended = STRBUF_INIT;
	char *want;

	/*
	 * git 2.26 puts the trailer right under a last line without
	 * its newline, and every git agrees on the message with it
	 */
	sb_adds(&ended, msg);
	if (ended.len && ended.buf[ended.len - 1] != '\n')
		sb_addch(&ended, '\n');
	want = git_trailers(sb_str(&ended), args);
	sb_release(&ended);
	trailers_add(msg, strlen(msg), ME, &got);
	unit_checks++;
	if (strcmp(sb_str(&got), want)) {
		unit_failures++;
		fprintf(stderr, "--- message:\n%s--- got:\n%s--- git:\n%s---\n",
			msg, sb_str(&got), want);
	}
	sb_release(&got);
	free(want);
}

static void test_cases(void)
{
	static const char *const msgs[] = {
		"",
		"title\n",
		"title\n\nSigned-off-by: A <a@a>\n",
		("drv: fix the probe\n\nbody text\n\nAcked-by: B <b@b>\n"
		 "Signed-off-by: A <a@a>\n"),
		/* text before a Signed-off-by, no blank line */
		"title\n\nbody text\nSigned-off-by: A <a@a>\n",
		/* three text lines and one trailer: not a block */
		"title\n\na\nb\nc\nd\nSigned-off-by: A <a@a>\n",
		/* no known trailer, some text: not a block */
		"title\n\ntext\nAcked-by: B\n",
		"title\n\nAcked-by : B\nToken:value\n",
		"title\n\nLink: https://x/y\n  continued\n\tand more\n",
		"title\n\nnot a token: x\n",
		"title\n\n:x\nSigned-off-by: A\n",
		"title\n\n(cherry picked from commit 1234)\nAcked-by: B\n",
		"title\n\nSigned-off-by: A\n# a comment\n\n\n",
		"title\n\nSigned-off-by: A\n---\nfoo: bar\n",
		"title only no newline",
		"title\nsecond title line\n\nSigned-off-by: A\n",
		"title\n\nSigned-off-by: A\n\n",
		"title\n\nFixes: 123456789abc (\"drv: x\")\nCc: x@y\n",
	};
	size_t i;

	for (i = 0; i < sizeof(msgs) / sizeof(*msgs); i++) {
		check_parse(msgs[i]);
		/* git interpret-trailers writes "Acked-by : B" anew */
		if (!strstr(msgs[i], "Acked-by : B"))
			check_add(msgs[i]);
	}
}

static unsigned long long seed = 42;

static unsigned rnd(unsigned n)
{
	seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
	return (unsigned)(seed >> 33) % n;
}

/* A random message: a title, maybe a body, a last paragraph of lines. */
static void random_message(struct strbuf *sb, bool plain)
{
	static const char *const lines[] = {
		"Signed-off-by: A <a@a>",
		ME,
		"Acked-by: B <b@b>",
		"Co-developed-by: C <c@c>",
		"Reviewed-by: D",
		"Fixes: 123456789abc (\"drv: x\")",
		"Link: https://lore/x",
		"some text",
		"text: with a colon later",
		"Token : spaced",
		"token:tight",
		"not a token: x",
		"(cherry picked from commit 0123)",
		" a continuation",
		"\ttab continuation",
		"# a comment",
		"---",
		"",
		"x",
	};
	unsigned n = plain ? 13 : sizeof(lines) / sizeof(*lines), k, i;

	sb_reset(sb);
	sb_adds(sb, rnd(4) ? "drv: a title\n" : "title: colon\n");
	if (rnd(3))
		sb_adds(sb, "\nbody line\n");
	if (rnd(4))
		sb_addch(sb, '\n');
	k = rnd(7);
	for (i = 0; i < k; i++) {
		unsigned j = rnd(n);

		/* the plain lines for adding: no text with a colon */
		if (plain && (j == 8 || j == 9 || j == 10 || j == 11))
			j = 7;
		sb_addf(sb, "%s\n", lines[j]);
	}
	if (!plain && rnd(5) == 0)
		sb_adds(sb, "\n");
}

static void test_random(void)
{
	const char *iters = getenv("FUZZ_ITERS");
	int n = iters ? atoi(iters) : 200, i;
	struct strbuf sb = STRBUF_INIT;

	for (i = 0; i < n; i++) {
		random_message(&sb, false);
		check_parse(sb_str(&sb));
		random_message(&sb, true);
		check_add(sb_str(&sb));
	}
	sb_release(&sb);
}

static void test_problems(void)
{
	CHECK_INT(trailers_problems("", ME), TR_NO_SIGNOFF);
	CHECK_INT(trailers_problems(ME, ME), 0);
	CHECK_INT(trailers_problems("signed-off-by: T <t@t>", ME), 0);
	CHECK_INT(trailers_problems("Acked-by: B\x1e" ME, ME), 0);
	CHECK_INT(trailers_problems("Co-developed-by: C <c@c>\x1e"
				    "Signed-off-by: C <c@c>\x1e" ME,
				    ME),
		  0);
	CHECK_INT(trailers_problems("Co-developed-by: C <c@c>\x1e" ME, ME),
		  TR_CODEV);
	CHECK_INT(trailers_problems(ME "\x1e" ME, ME), TR_DUPLICATE);
	CHECK_INT(trailers_problems("some text\x1e" ME, ME), TR_TEXT);
}

/* msg tidied with order (NULL: the default), and whether it changed. */
static void check_tidy(const char *msg, const char *order, const char *want)
{
	struct strbuf out = STRBUF_INIT;
	bool changed = trailers_tidy(msg, strlen(msg), ME, order, &out);

	CHECK_STR(sb_str(&out), want);
	CHECK_INT(changed, strcmp(msg, want) != 0);
	sb_release(&out);
}

static void test_tidy(void)
{
	/* the kernel's order, you last, Change-Id after you */
	check_tidy("t\n\nChange-Id: I1\n" ME "\nAcked-by: A <a@a>\n"
		   "Fixes: 0123456789ab (\"x\")\n",
		   NULL,
		   "t\n\nFixes: 0123456789ab (\"x\")\nAcked-by: A <a@a>\n" ME
		   "\nChange-Id: I1\n");
	/* the same trailer once, a chain of Signed-off-by kept in order */
	check_tidy("t\n\nSigned-off-by: B <b@b>\nReviewed-by: R <r@r>\n"
		   "Signed-off-by: A <a@a>\nReviewed-by: R <r@r>\n",
		   NULL,
		   "t\n\nSigned-off-by: B <b@b>\nSigned-off-by: A <a@a>\n"
		   "Reviewed-by: R <r@r>\n");
	/* Co-developed-by with its Signed-off-by, found or added */
	check_tidy("t\n\nCo-developed-by: C <c@c>\nTested-by: X <x@x>\n"
		   "Signed-off-by: C <c@c>\nCo-developed-by: D <d@d>\n" ME "\n",
		   NULL,
		   "t\n\nCo-developed-by: C <c@c>\nSigned-off-by: C <c@c>\n"
		   "Co-developed-by: D <d@d>\nSigned-off-by: D <d@d>\n"
		   "Tested-by: X <x@x>\n" ME "\n");
	/* a continuation stays with its trailer, text goes first */
	check_tidy("t\n\nSigned-off-by: T <t@t>\nLink: https://x\n"
		   "  /more\nAcked-by: A <a@a>\n",
		   NULL,
		   "t\n\nAcked-by: A <a@a>\nLink: https://x\n  /more\n" ME
		   "\n");
	/* an order of one's own, the rest where * is */
	check_tidy("t\n\nAcked-by: A <a@a>\nX-Foo: 1\nLink: l\n",
		   "Link, *, Acked-by",
		   "t\n\nLink: l\nX-Foo: 1\nAcked-by: A <a@a>\n");
	/* tidy already, and no block */
	check_tidy("t\n\nFixes: 1\n" ME "\n", NULL, "t\n\nFixes: 1\n" ME "\n");
	check_tidy("t\n\nbody\n", NULL, "t\n\nbody\n");
	/* a hook's second Change-Id goes, the first stays */
	check_tidy("t\n\nChange-Id: I1\n" ME "\nChange-Id: I2\n", NULL,
		   "t\n\n" ME "\nChange-Id: I1\n");
}

#define CID_A "I0123456789abcdef0123456789abcdef01234567"
#define CID_B "Ifedcba9876543210fedcba9876543210fedcba98"

static void test_change_id(void)
{
	struct strbuf out = STRBUF_INIT;

	CHECK_INT(trailers_change_id("t\n\nAcked-by: A <a@a>\nChange-Id: " CID_A
				     "\n",
				     74, &out),
		  true);
	CHECK_STR(sb_str(&out), CID_A);
	CHECK_INT(trailers_change_id("t\n\nbody\n", 8, &out), false);
	/* a squash joined two messages: the target's id only, at the end */
	message_keep_change_id("b\n\nChange-Id: " CID_A "\n\nd\n\n"
			       "Change-Id: " CID_B "\n",
			       CID_A, &out);
	CHECK_STR(sb_str(&out), "b\n\nd\n\nChange-Id: " CID_A "\n");
	/* an amend! message without one gets the target's */
	message_keep_change_id("new\n\n" ME "\n", CID_A, &out);
	CHECK_STR(sb_str(&out), "new\n\n" ME "\nChange-Id: " CID_A "\n");
	/* no id to keep: as it was */
	message_keep_change_id("m\n\nChange-Id: " CID_B "\n", "", &out);
	CHECK_STR(sb_str(&out), "m\n\nChange-Id: " CID_B "\n");
	/* two in a block are a problem, the same one twice a duplicate */
	CHECK_INT(trailers_problems("Change-Id: I1\x1e"
				    "Change-Id: I2\x1e",
				    NULL),
		  TR_CHANGE_IDS);
	CHECK_INT(trailers_problems("Change-Id: I1\x1e"
				    "Change-Id: I1\x1e",
				    NULL),
		  TR_DUPLICATE);
	sb_release(&out);
}

/* A person is "Name <local@domain>", nothing less and nothing after. */
static void test_person(void)
{
	static const char *const bad[] = {
		"<@>",
		"Ann <@x>",
		"Ann <ann@>",
		"<ann@x>",
		"  <ann@x>",
		"Ann",
		"Ann <annx>",
		"Ann <ann@x",
		"Ann ann@x>",
		"Ann <ann@x> ",
		"Ann <ann@x>.",
		"Ann <a@b@c>",
		"Ann <a b@c>",
		"Ann <<ann@x>",
		"Ann <ann@x>>",
		"Ann > <ann@x>",
		"",
	};
	static const char *const ok[] = {
		"Ann <ann@x>",		"Ann Example <ann.e+lkml@example.org>",
		"Åsa Öberg <asa@x.se>", "A <a@b>",
		"\"Ann, E\" <ann@x>",
	};
	size_t i;

	for (i = 0; i < sizeof(ok) / sizeof(*ok); i++)
		CHECK(trailer_person_ok(ok[i]));
	for (i = 0; i < sizeof(bad) / sizeof(*bad); i++)
		CHECK(!trailer_person_ok(bad[i]));
}

int main(void)
{
	RUN(test_cases);
	RUN(test_random);
	RUN(test_problems);
	RUN(test_tidy);
	RUN(test_change_id);
	RUN(test_person);
	return unit_done("test_trailers");
}
