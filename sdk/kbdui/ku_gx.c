/*
 * ku_gx.c - kbdui's drawing: carries out the draw list (ku_core.c) with
 * lytgx's GX half, and gives the font's text metrics. libogc. Public domain.
 */

#include "ku_int.h"

void kbdui_draw(kbdui *ui, const lg_view *v) {
	ku_op ops[KU_OPS];
	int n = ku_draw_list(ui, ops, KU_OPS), i;
	lg_view screen = *v;

	if (!n)
		return;
	// The caller's window is in the plane; the layouts are laid out on the screen (lg_set_aspect).
	screen.win_w *= lg_stretch(ui->art->aspect);
	lg_begin(&screen);
	for (i = 0; i < n; ++i) {
		lg_layout *l = ku_layout(ui, ops[i].part);

		switch (ops[i].op) {
		case KU_OP_FILL:
			lg_draw_fill(l, ops[i].pane);
			break;
		case KU_OP_LAYOUT:
			if (ops[i].relayout)
				lg_relayout(l);
			// The letters' paper in the letter font (its texts all name WiiBitmapFontType2), when the art has it.
			lg_draw(l, ku_is_letter(ops[i].part) && ui->art->font2 ? ui->art->font2 : ui->art->font);
			break;
		case KU_OP_RECT:
			lg_fill(ops[i].r, ops[i].rgba);
			break;
		}
	}
}

int ku_font_caret(void *font, lg_layout *l, const char *pane, int pos, lg_rect *out) {
	return lg_text_caret(l, lg_font_wf(font), pane, pos, out);
}

float ku_font_advance(void *font, const lg_pane *p, uint32_t code) {
	return lg_text_advance(lg_font_wf(font), p, code);
}
