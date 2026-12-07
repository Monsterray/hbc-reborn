/*
 * ku_textbox.c - kbdui's text box (fs_VK_textBox_a): the text being typed,
 * and the Wii's red caret. The box lays the text out in the rows the Menu
 * does (ku_wrap.c: at words with word wrap, at the character without) and
 * shows a window of two of them that scrolls by whole rows to the caret's
 * after an edit or a caret move (smoothly, 15 frames), as the Menu's
 * textinput::inputform::Base does; Up and Down move by those rows. With no
 * advance to measure with (an app's own art), the text's last bytes. The big
 * box (ku_bigbox.c) shows one line, never broken into rows. Public domain.
 */

#include <string.h>

#include "ku_int.h"

/* The end of the text the box shows when it cannot measure its rows: the
 * box's two lines (T_2l_TextBox) hold about this many bytes of the system
 * font's Latin text (kbdtest.c's choice since 2026-11-22). */
#define TAIL_BYTES 70

/* The caret: the Wii draws a red bar (recording 2026-11-27), 2.5 units of the
 * plane wide, a unit left of the glyph cell it stands before. */
#define CARET_RGBA 0xC8203CFFu

/* The typed text's colour in the normal box (lytgx: a tint replaces a text's colour). */
#define TEXT_RGBA 0x0072FFFFu
#define CARET_W 2.5f
#define CARET_DX -1.0f

int ku_textbox_tail(const kbd_text *t, uint32_t mask, char *s, size_t size, int *caret) {
	size_t from = t->len > TAIL_BYTES ? t->len - TAIL_BYTES : 0, i, at = 0;
	int points = 0;

	*caret = -1;
	while (from && ((uint8_t) t->buf[from] & 0xC0) == 0x80)
		++from;   // start on a character
	for (i = from; i <= t->len && at + 4 < size; ++i) {
		int first = i < t->len && ((uint8_t) t->buf[i] & 0xC0) != 0x80;

		if (i == t->cursor)
			*caret = points;
		if (i == t->len)
			break;
		if (!mask)
			s[at++] = t->buf[i];
		else if (first)
			at += (size_t) kbd_utf8_put(mask, s + at);   // one mask character for each of the text's
		points += first;
	}
	s[at] = 0;
	return (int) at;
}

/* How many rows the box's text pane holds: its height over the Menu's line
 * height (getLineHeight 0x814356DC: the font's height plus the line spacing,
 * times the pane's scale, 1 here), at least one. T_2l_TextBox: 76 / 37, two. */
static int rows_held(const lg_pane *p) {
	float lh = p->p.font_size[1] + p->p.line_space;
	int n = lh > 0 ? (int) (p->size[1] / lh) : 1;

	return n > 0 ? n : 1;
}

/* The Menu's line height (getLineHeight 0x814356DC): the font's height plus
 * the line spacing, times the pane's scale (1 here). T_2l_TextBox: 37. */
static float line_h(const lg_pane *p) {
	return p->p.font_size[1] + p->p.line_space;
}

/* What the box shows with word wrap: rows first..last of the n rows of the
 * text, each its own line (a '\n' between them), each character as mask when
 * it is not 0, and where the caret is in that (code points, -1 when its row
 * is not among them). The bytes written. */
static int show_rows(const kbd_text *t, const ku_row *rows, int n, int first, int last, uint32_t mask, char *s,
                     size_t size, int *caret) {
	int r, at_row = ku_row_of(rows, n, t->cursor), points = 0;
	size_t at = 0;

	*caret = -1;
	for (r = first; r <= last && r < n && at + 5 < size; ++r) {
		size_t i;

		if (r > first) {
			s[at++] = '\n';
			++points;
		}
		for (i = rows[r].start; i <= rows[r].end && at + 5 < size; ++i) {
			int lead = i < rows[r].end && ((uint8_t) t->buf[i] & 0xC0) != 0x80;

			if (r == at_row && i == t->cursor)
				*caret = points;
			if (i == rows[r].end)
				break;
			if (!mask)
				s[at++] = t->buf[i];
			else if (lead)
				at += (size_t) kbd_utf8_put(mask, s + at);
			points += lead;
		}
	}
	s[at] = 0;
	return (int) at;
}

void ku_box_sync(kbdui *ui, int part) {
	lg_layout *l = ku_layout(ui, part);
	lg_pane *p = lg_find(l, KU_BOX_TEXT);
	uint32_t mask = ui->cfg->secret ? KU_SECRET_CHAR : 0;
	char s[KU_TEXT_BYTES + 64];

	ui->box.nrows = 0;
	if (part == KBDUI_PART_TEXTBOX && ui->art->advance && p) {
		// The rows the Menu lays the whole text out in (at words with word wrap, at the character without). The
		// Menu draws them all, moved up by its scroll and cut by a scissor at the pane (LayoutByNW4R::draw
		// 0x81425FD8, textdrawer::Base::beginDraw's GXSetScissor); kbdui puts in only the rows that reach into the
		// box (the held ones and the one partly shown while it scrolls: lytgx draws 32 lines at most), moved up
		// by the scroll past the first of them, and clips the pane by its own rectangle the same way.
		int n = ku_box_rows(ui, part, ui->box.rows, KU_ROWS_MAX), first, last;
		float lh = line_h(p);

		if (n > KU_ROWS_MAX)
			n = KU_ROWS_MAX;   // cannot happen (KU_ROWS_MAX's bound); the stored ones only
		ui->box.nrows = n;
		ui->box.held = rows_held(p);
		ui->box.lh = lh;
		ui->box.height = p->size[1];
		first = lh > 0 ? (int) (ui->box.scroll / lh) : 0;
		if (first > n - 1)
			first = n - 1;
		if (first < 0)
			first = 0;
		for (last = first; last + 1 < n && (last + 1) * lh < ui->box.scroll + p->size[1]; ++last)
			;
		ui->box.first = first;
		show_rows(&ui->k.text, ui->box.rows, n, first, last, mask, s, sizeof(s), &ui->box.caret);
		// The pen one unit in (the Menu's SetCursor(getScale().x, mfScrollY)), and up by the scroll.
		lg_text_offset(l, KU_BOX_TEXT, KU_ROW_X0, first * lh - ui->box.scroll);
		lg_clip(l, KU_BOX_TEXT, KU_BOX_TEXT, LG_CLIP_ALL, LG_CLIP_ALL);
	} else {
		ku_textbox_tail(&ui->k.text, mask, s, 160, &ui->box.caret);
	}
	lg_text(l, KU_BOX_TEXT, s);
	// The hint where the text goes, in the file's grey (T_title_text: 0xBEBEBE over 0xC4C4C4), while
	// the text is empty: the Wii Menu's title text as its parental PIN uses it (iplParentalDialog.cpp,
	// stt_wait_input: the title set while the PIN is empty, cleared once it is not). Not kbdui_hint: the
	// start syncs the parts before the state leaves HIDDEN.
	lg_text(l, KU_BOX_HINT, ui->k.text.len ? "" : ui->hint);
}

int ku_box_draw(kbdui *ui, int part, ku_op *ops, int max) {
	lg_layout *l = ku_layout(ui, part);
	lg_rect c;
	int n = 0;

	if (max < 1)
		return 0;
	memset(ops, 0, (max < 2 ? 1 : 2) * sizeof(*ops));
	ops[n].op = KU_OP_LAYOUT;
	ops[n++].part = part;
	if (max >= 2 && ui->box.caret >= 0 && ui->art->caret &&
			!ui->art->caret(ui->art->caret_ctx, l, KU_BOX_TEXT, ui->box.caret, &c)) {
		const lg_pane *p = lg_find(l, KU_BOX_TEXT);

		// Cut to the text pane, top and bottom, where the text is (the normal box's rows): the Menu draws the
		// caret inside the box's scissor, so a caret on a row scrolling out shows only its part in the box.
		if (p && part == KBDUI_PART_TEXTBOX && ui->box.nrows) {
			lg_rect r = lg_pane_rect(p);
			float y0 = c.y > r.y ? c.y : r.y, y1 = c.y + c.h < r.y + r.h ? c.y + c.h : r.y + r.h;

			if (y1 <= y0)
				return n;
			c.y = y0;
			c.h = y1 - y0;
		}
		ops[n].op = KU_OP_RECT;
		ops[n].part = part;
		ops[n].pane = "(caret)";
		// The caret's place is on the screen (the text's); its size is measured in the plane.
		ops[n].r = (lg_rect) { c.x + CARET_DX * l->stretch, c.y, CARET_W * l->stretch, c.h };
		// It fades with the box as the keyboard appears and disappears (its place moves with the box already).
		ops[n++].rgba = (CARET_RGBA & ~0xFFu) | (uint32_t) ((CARET_RGBA & 0xFFu) * ui->tr_fade + 0.5f);
	}
	return n;
}

/* ---- The window on the rows: the Menu's inputform::Base ---- */

/* The scroll's length: autoScroll and doScroll animate over 15 frames (lbl_81694D88). */
#define SCROLL_FRAMES 15.0f

/* The normal text box lays its text out in rows (an advance to measure with, its pane). */
static int box_rows_on(const kbdui *ui) {
	return ku_part_shown(ui, KBDUI_PART_TEXTBOX) && ui->box.nrows > 0 && ui->box.lh > 0;
}

static void box_seen(kbdui *ui) {
	ku_snap s;

	ku_snap_take(ui, &s);
	ui->box.seen_text = s.text;
	ui->box.seen_len = s.len;
	ui->box.seen_cursor = s.cursor;
}

void ku_box_reset(kbdui *ui) {
	ui->box.scroll = 0;
	ui->box.first = 0;
	ui->box.anim.on = 0;
	ui->box.follow = 0;
	ui->box.up = ui->box.down = 0;
	box_seen(ui);   // the initial text is no edit (Base::init sets mfScrollY 0, not the flag)
}

/* The scroll animated from where it is to `to` (util::Animation, 15 frames). */
static void scroll_to(kbdui *ui, float to) {
	ui->box.anim.on = 1;
	ui->box.anim.t0 = ui->now;
	ui->box.anim.from = ui->box.scroll;
	ui->box.anim.to = to;
}

int ku_box_calc(kbdui *ui) {
	ku_snap s;
	float lh = ui->box.lh, was = ui->box.scroll;
	int up, down;

	if (!box_rows_on(ui))
		return 0;
	// An edit or a caret move since the last calc (a command that asked for one set follow already: the Menu's
	// onCommand and moveCursor* set meScrollFlag whether anything changed or not).
	ku_snap_take(ui, &s);
	if (s.text != ui->box.seen_text || s.len != ui->box.seen_len || s.cursor != ui->box.seen_cursor) {
		ui->box.follow = 1;
		box_seen(ui);
	}
	if (ui->box.anim.on) {
		// util::Animation::getValue 0x8141F30C: hermiteInterporation with both slopes 0, a smoothstep.
		float f = (float) (ui->now - ui->box.anim.t0) * KU_FRAMES_PER_MS, u = f / SCROLL_FRAMES;

		if (f >= SCROLL_FRAMES) {
			ui->box.scroll = ui->box.anim.to;
			ui->box.anim.on = 0;
		} else {
			ui->box.scroll = ui->box.anim.from + u * u * (3 - 2 * u) * (ui->box.anim.to - ui->box.anim.from);
		}
	} else if (ui->box.follow) {
		// autoScroll 0x81420CA8, only while no scroll runs: the caret row's middle kept inside the box, by the
		// fewest whole rows. A flag set while a scroll runs waits for it to end.
		float mid = ku_row_of(ui->box.rows, ui->box.nrows, ui->k.text.cursor) * lh - ui->box.scroll + lh * 0.5f;
		int n = 0;

		if (mid < 0)
			n = (int) (mid / lh - 1.0f);   // toward 0, as the Menu's fctiwz: negative, rows up
		else if (mid >= ui->box.height)
			n = (int) ((mid - ui->box.height) / lh) + 1;
		if (n) {
			scroll_to(ui, ui->box.scroll + n * lh);
			ku_feedback_push(ui, KBDUI_FB_SCROLL, n < 0 ? -1 : 1);   // onSE(11), SE_LINE_SCROLL
		}
		ui->box.follow = 0;
	}
	// The arrows' rule (LayoutByNW4R::calc 0x814261A0, only at rest): rows above the window, rows below the ones
	// it holds.
	if (!ui->box.anim.on) {
		up = ui->box.scroll > 0;
		down = ui->box.scroll < (ui->box.nrows - ui->box.held) * lh;
		ui->box.up = up;
		ui->box.down = down;
	}
	return ui->box.scroll != was;
}

int ku_box_row_move(kbdui *ui, int dir) {
	kbd_action a = dir < 0 ? KBD_UP : KBD_DOWN;
	const kbd_text *t = &ui->k.text;
	float lh = ui->box.lh, x, cy, y;
	int n, r, to;

	if (!box_rows_on(ui))
		return ku_act(ui, a);   // no rows to move by: the text's lines
	if (!ku_action_allowed(ui, a))
		return KBD_EV_NONE;
	// The rows of the text as it is now (a command before this one in the same frame may have changed it).
	n = ui->box.nrows = ku_box_rows(ui, KBDUI_PART_TEXTBOX, ui->box.rows, KU_ROWS_MAX);
	r = ku_row_of(ui->box.rows, n, t->cursor);
	x = ku_box_pen(ui, KBDUI_PART_TEXTBOX, &ui->box.rows[r], t->cursor);   // cursorX
	cy = r * lh - ui->box.scroll;   // cursorY: the caret row's top in the box
	if (dir < 0) {
		// The first row: to the text's start. Else the row above, or the row just above the window when the
		// caret is above it (max(cursorY, 0)).
		if (r == 0)
			return kbd_set_cursor(&ui->k, 0);
		y = 1 + (cy > 0 ? cy : 0) - lh;
	} else {
		if (r >= n - 1)
			return kbd_set_cursor(&ui->k, t->len);
		y = 1 + cy + lh;
	}
	y += ui->box.scroll;   // calcCursorPos: y -= mfScrollY, the text's own
	to = y > 0 ? (int) (y / lh) : 0;
	if (to > n - 1)
		to = n - 1;
	return kbd_set_cursor(&ui->k, ku_box_pos(ui, KBDUI_PART_TEXTBOX, &ui->box.rows[to], x));
}

int ku_box_over(kbdui *ui, size_t *at) {
	int part = ku_part_shown(ui, KBDUI_PART_TEXTBOX) ? KBDUI_PART_TEXTBOX : KBDUI_PART_BIGBOX, n;
	lg_layout *l = ku_layout(ui, part);

	if (!ui->cfg->rows)
		return 0;
	// The rows the next sync lays out anyway (ku_box_sync's, kept in step with it); without an advance (or in the
	// big box) the text's lines.
	n = ku_box_rows(ui, part, ui->box.rows, KU_ROWS_MAX);
	ui->box.nrows = part == KBDUI_PART_TEXTBOX && ui->art->advance && l && lg_find(l, KU_BOX_TEXT) ? n : 0;
	return ku_box_cut(ui, part, ui->box.rows, n, ui->cfg->rows, at);
}

int kbdui_textbox(const kbdui *ui, kbdui_textbox_info *out) {
	memset(out, 0, sizeof(*out));
	if (ui->state == KBDUI_HIDDEN || ui->state == KBDUI_HIDDEN_AFTER_DISAPPEAR ||
			!ku_part_shown(ui, KBDUI_PART_TEXTBOX))
		return -1;
	out->rows = ui->box.nrows;
	out->held = ui->box.nrows ? ui->box.held : 0;
	out->first = ui->box.first;
	out->caret_row = ui->box.nrows ? ku_row_of(ui->box.rows, ui->box.nrows, ui->k.text.cursor) : 0;
	out->scroll = ui->box.scroll;
	out->scrolling = ui->box.anim.on;
	out->up = ui->box.up;
	out->down = ui->box.down;
	return 0;
}

static void sync(kbdui *ui, int fresh) {
	lg_layout *l = ku_layout(ui, KBDUI_PART_TEXTBOX);

	(void) fresh;
	lg_hide(l, "N_txt_scrl", 1);       // the scroll bar: the box does not scroll yet
	// The typed text is the big box's blue, not the file's dark grey 0x404040: the Menu sets it in code
	// (frames of the 4.3U Menu, big_text_frames_2026-12-06.md: (0, 114, 255) in both boxes).
	lg_tint(l, KU_BOX_TEXT, TEXT_RGBA);
	ku_box_sync(ui, KBDUI_PART_TEXTBOX);
}

static int draw(kbdui *ui, ku_op *ops, int max) {
	return ku_box_draw(ui, KBDUI_PART_TEXTBOX, ops, max);
}

const ku_part ku_part_textbox = {
	.name = "textbox",
	.layout = "fs_VK_textBox_a",
	.sync = sync,
	.draw = draw,
};
