// SPDX-License-Identifier: MIT
/* The message of the status line, information, a miss, a refusal or a warning. */
#include "ui/base/msg.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum msg_kind { MSG_INFO, MSG_MISS, MSG_REFUSE, MSG_WARN };

/*
 * What a refusal box says could not be done, where the action's name
 * says it badly ("Can't fixup to"). The others take their name.
 */
static const char *const refuse_what[NACTIONS] = {
	[ACT_FIXUP] = "move",
	[ACT_FIXUP_COMMIT] = "make a fixup! commit",
	[ACT_AMEND_COMMIT] = "make an amend! commit",
	[ACT_SIGNOFF_SERIES] = "sign off",
	[ACT_TRAILERS] = "add a trailer",
};

static void vset_msg(enum msg_kind kind, const char *fmt, va_list ap)
{
	struct strbuf f = STRBUF_INIT;

	/* {action} in the format becomes the key bound to it */
	keys_subst(&ui.keys, fmt, &f, true);
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
	vsnprintf(ui.msg.text, sizeof(ui.msg.text), sb_str(&f), ap);
#pragma GCC diagnostic pop
	sb_release(&f);
	ui.msg.hint[0] = '\0';
	ui.msg.err = kind != MSG_INFO;
	ui.msg.box = ui.msg.text[0] && (kind == MSG_REFUSE || kind == MSG_WARN);
	ui.msg.top = 0;
	if (kind == MSG_WARN) {
		snprintf(ui.msg.title, sizeof(ui.msg.title), "Warning");
	} else if (kind == MSG_REFUSE && ui.cur_act != ACT_NONE &&
		   *actions[ui.cur_act].name) {
		const char *what = refuse_what[ui.cur_act];
		char *p;

		/* "Can't split", "Can't stage file", "Can't move" */
		snprintf(ui.msg.title, sizeof(ui.msg.title), "Can't %s",
			 what ? what : actions[ui.cur_act].name);
		for (p = ui.msg.title; *p; p++)
			if (*p == '-')
				*p = ' ';
	} else {
		snprintf(ui.msg.title, sizeof(ui.msg.title), "Not done");
	}
}

void set_msg(bool err, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vset_msg(err ? MSG_REFUSE : MSG_INFO, fmt, ap);
	va_end(ap);
}

void set_miss(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vset_msg(MSG_MISS, fmt, ap);
	va_end(ap);
}

void set_warn(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vset_msg(MSG_WARN, fmt, ap);
	va_end(ap);
}

void msg_clear(void)
{
	ui.msg.text[0] = '\0';
	ui.msg.hint[0] = '\0';
	ui.msg.err = false;
	ui.msg.box = false;
}

void msg_repo_err(void)
{
	struct strbuf t = STRBUF_INIT;

	/* {finish} and {abort} in the core's messages become the keys */
	keys_subst(&ui.keys, repo_err_text(ui.r), &t, false);
	if (ui.r->err_detail.len) {
		size_t keep = sizeof(ui.msg.text) - t.len - 16;
		/* what git said (a hook): its end, if it does not all fit */
		const char *d = ui.r->err_detail.buf;

		if (ui.r->err_detail.len > keep) {
			d += ui.r->err_detail.len - keep;
			d += strcspn(d, "\n");
			if (*d)
				d++;
			set_msg(true, "%s\n\n...\n%s", t.buf, d);
		} else {
			set_msg(true, "%s\n\n%s", t.buf, d);
		}
	} else {
		set_msg(true, "%s", t.buf);
	}
	sb_release(&t);
	sb_reset(&ui.r->err);
	sb_reset(&ui.r->err_detail);
}

void msg_undo_hint(void)
{
	char key[24];

	if (!ui.msg.text[0] || !ui.r->recorded || ui.msg.err || ui.msg.box ||
	    ui.split.active || ui.series.op != OP_NONE ||
	    !keymap_key(&ui.keys, ACT_UNDO, key, sizeof(key)))
		return;
	snprintf(ui.msg.hint, sizeof(ui.msg.hint), "  %s: undo", key);
}
