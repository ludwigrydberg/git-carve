/* SPDX-License-Identifier: MIT */
#ifndef CARVE_JSON_H
#define CARVE_JSON_H

#include "base/util.h"

/* The JSON of the editor protocol (git-carve-serve). */

/*
 * s as a JSON string added to out. A byte that is no UTF-8 becomes
 * U+FFFD, which is enough for the text of diffs and messages.
 */
void json_add_str(struct strbuf *out, const char *s, size_t len);
/* ,"key":"s" added to out, a field after the first of an object. */
void json_add_field(struct strbuf *out, const char *key, const char *s,
		    size_t len);

/*
 * A field of a request: a string (also a number, or true and false as
 * "true" and "false"), or a list of strings. null leaves both empty.
 */
struct json_field {
	char *key;
	char *str;
	struct argv list;
	bool is_list;
};

struct json_obj {
	struct json_field *f;
	size_t n;
};

/*
 * A JSON object of such fields, as {"op":"stage","paths":["a.c"]}, on one
 * line. Returns -1 (o empty) when line is no such object.
 */
int json_read_object(const char *line, struct json_obj *o);
void json_obj_release(struct json_obj *o);
/* The string of key, NULL when it has none. */
const char *json_get(const struct json_obj *o, const char *key);
/* Whether key is true. */
bool json_get_bool(const struct json_obj *o, const char *key);
/* The list of key, NULL when it has none. */
const struct argv *json_get_list(const struct json_obj *o, const char *key);

#endif
