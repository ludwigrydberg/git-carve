// SPDX-License-Identifier: MIT
/* The Message pane, the commit message being written. */
#include "ui/draw/msgpane.h"
#include "shared/message.h"
#include "ui/view/state.h"
#include "ui/view/sview.h"
#include "ui/base/text.h"
#include "ui/draw/frame.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

void draw_message(void)
{
	int x = ui.dp[0].x, w = ui.dp[0].w, y = ui.lay.msg_y, i;
	const struct strbuf *m = pane_message();
	const char *p = sb_str(m), *end = p + m->len, *l;
	static const char *const empty[] = {
		"No message yet.",
		"Here {edit} writes it in your editor, {commit} commits with it.",
		"{message-pane} hides this pane.",
	};
	char cc = commit_comment_char(ui.r);
	char title[48], lab[32];
	size_t len, k = 0;

	/* the message of the commit shown ("Message of ~2") */
	snprintf(title, sizeof(title), "Message");
	if (ui.ccommit) {
		sv_label(ui.cpos, lab, sizeof(lab));
		snprintf(title, sizeof(title), "Message of %s", lab);
	}
	draw_pane_frame(P_MESSAGE, title, NULL);
	draw_scroll_thumb(P_MESSAGE, ui.draft_top, (size_t)ui.lay.msg_h,
			  count_lines(p, m->len));
	for (i = 0; i < ui.lay.msg_h; i++)
		fill_line(y + i, x, w);
	if (!m->len) {
		attron(A_DIM);
		for (i = 0; i < 3 && i < ui.lay.msg_h; i++)
			puts_keys(y + i, x + 2, w - 2, empty[i]);
		attroff(A_DIM);
		return;
	}
	i = 0;
	while ((l = next_line(&p, end, &len)) && i < ui.lay.msg_h) {
		char buf[1024];

		if (k++ < ui.draft_top)
			continue;
		snprintf(buf, sizeof(buf), "%.*s", (int)len, l);
		/* the subject bold, comments (notes, git's help) dim */
		if (len && l[0] == cc)
			attron(A_DIM);
		else if (k == 1)
			attron(A_BOLD);
		puts_at(y + i, x + 2, w - 2, buf);
		attroff(A_DIM | A_BOLD);
		i++;
	}
}
