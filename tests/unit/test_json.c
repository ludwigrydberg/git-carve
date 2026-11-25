// SPDX-License-Identifier: MIT
/* The JSON of the editor protocol, written and read back. */
#include "base/json.h"
#include "unit.h"

#include <stdlib.h>
#include <string.h>

static void check_str(const char *s, size_t len, const char *want)
{
	struct strbuf sb = STRBUF_INIT;

	json_add_str(&sb, s, len);
	CHECK_STR(sb_str(&sb), want);
	sb_release(&sb);
}

static void test_write(void)
{
	struct strbuf sb = STRBUF_INIT;

	check_str("a.c", 3, "\"a.c\"");
	check_str("say \"hi\"\\", strlen("say \"hi\"\\"),
		  "\"say \\\"hi\\\"\\\\\"");
	check_str("a\nb\tc\x01\x7f", strlen("a\nb\tc\x01\x7f"),
		  "\"a\\nb\\tc\\u0001\\u007f\"");
	/* UTF-8 as it is, and a byte that is none as U+FFFD */
	check_str("\xc3\xa9\xe6\xbc\xa2", 5, "\"\xc3\xa9\xe6\xbc\xa2\"");
	check_str("a\xff"
		  "b",
		  3, "\"a\\ufffdb\"");
	check_str("\xc3", 1, "\"\\ufffd\"");
	/* a NUL in the middle is kept, as \u0000 */
	check_str("a\0b", 3, "\"a\\u0000b\"");
	sb_adds(&sb, "{\"ok\":true");
	json_add_field(&sb, "err", "no", 2);
	sb_addch(&sb, '}');
	CHECK_STR(sb_str(&sb), "{\"ok\":true,\"err\":\"no\"}");
	sb_release(&sb);
}

static void test_read(void)
{
	const struct argv *l;
	struct json_obj o;

	CHECK_INT(json_read_object("{\"op\":\"stage\", \"path\":\"a b.c\","
				   " \"n\": 12, \"all\": true, \"no\": false,"
				   " \"x\": null, \"paths\":[\"p\", \"q\"],"
				   " \"none\": []}",
				   &o),
		  0);
	CHECK_STR(json_get(&o, "op"), "stage");
	CHECK_STR(json_get(&o, "path"), "a b.c");
	CHECK_STR(json_get(&o, "n"), "12");
	CHECK(json_get_bool(&o, "all"));
	CHECK(!json_get_bool(&o, "no"));
	CHECK(!json_get_bool(&o, "missing"));
	CHECK(!json_get(&o, "x"));
	CHECK(!json_get(&o, "paths"));
	l = json_get_list(&o, "paths");
	CHECK(l && l->n == 2);
	if (l && l->n == 2) {
		CHECK_STR(l->v[0], "p");
		CHECK_STR(l->v[1], "q");
	}
	l = json_get_list(&o, "none");
	CHECK(l && l->n == 0);
	CHECK(!json_get_list(&o, "op"));
	json_obj_release(&o);

	/* escapes, \u with a surrogate pair, an empty object */
	CHECK_INT(json_read_object("{\"t\":\"a\\n\\\"\\u00e9\\ud83d\\ude00\"}",
				   &o),
		  0);
	CHECK_STR(json_get(&o, "t"), "a\n\"\xc3\xa9\xf0\x9f\x98\x80");
	json_obj_release(&o);
	CHECK_INT(json_read_object("  {}  ", &o), 0);
	CHECK_INT((int)o.n, 0);
	json_obj_release(&o);

	/* what is no request */
	CHECK_INT(json_read_object("garbage", &o), -1);
	CHECK_INT(json_read_object("[\"stage\"]", &o), -1);
	CHECK_INT(json_read_object("{\"a\":\"b\"", &o), -1);
	CHECK_INT(json_read_object("{\"a\" \"b\"}", &o), -1);
	CHECK_INT(json_read_object("{\"a\":[1]}", &o), -1);
	CHECK_INT(json_read_object("{\"a\":\"\\q\"}", &o), -1);
	CHECK_INT(json_read_object("{\"a\":\"b\"} x", &o), -1);
	CHECK_INT(json_read_object("{\"a\":nul}", &o), -1);
}

int main(void)
{
	RUN(test_write);
	RUN(test_read);
	return unit_done("json");
}
