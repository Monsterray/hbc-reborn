/*
 * ku_focus.c - kbdui's buttons and focus: B_ hit panes paired with their
 * visuals, the focus found again after a refresh, the D-pad and the pointer.
 * Public domain.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ku_int.h"

/* The Wii Menu pairs a hit pane B_x with its visual P_x or W_x by swapping
 * the first letter (tiNw4rManager). The hit pane of visual `name`, or NULL. */
static lg_pane *hit_pane(lg_layout *l, const char *name) {
	char b[KBDUI_NAME];

	if ((name[0] != 'P' && name[0] != 'W') || name[1] != '_')
		return NULL;
	snprintf(b, sizeof(b), "B%s", name + 1);
	return lg_find(l, b);
}

ku_button *ku_button_add(kbdui *ui, int part, const char *name, int kind, ku_press press, int arg) {
	lg_layout *l = ku_layout(ui, part);
	lg_pane *p;
	ku_button *b;

	if ((ui->modal >= 0 && part != ui->modal) || !l || ui->n >= KU_BUTTONS || !(p = lg_find(l, name)))
		return NULL;
	b = &ui->b[ui->n++];
	b->part = part;
	b->vis = p;
	b->hit = hit_pane(l, name);
	if (!b->hit)
		b->hit = p;
	snprintf(b->name, sizeof(b->name), "%s", name);
	b->kind = kind;
	b->press = press;
	b->arg = arg;
	b->within = NULL;
	b->pointer_only = 0;
	return b;
}

void ku_button_addf(kbdui *ui, int part, const char *fmt, int i, int kind, ku_press press, int arg) {
	char name[KBDUI_NAME];

	snprintf(name, sizeof(name), fmt, i);
	ku_button_add(ui, part, name, kind, press, arg);
}

lg_rect ku_button_rect(const ku_button *b, lg_layout *l) {
	lg_rect r, w;
	float x0, x1, y0, y1;

	if (l->dirty)
		lg_relayout(l);
	r = ku_plane_rect(l, lg_pane_rect(b->vis));
	if (!b->within)
		return r;
	w = ku_plane_rect(l, lg_pane_rect(b->within));
	x0 = r.x > w.x ? r.x : w.x;
	y0 = r.y > w.y ? r.y : w.y;
	x1 = r.x + r.w < w.x + w.w ? r.x + r.w : w.x + w.w;
	y1 = r.y + r.h < w.y + w.h ? r.y + r.h : w.y + w.h;
	return (lg_rect) { x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0 };
}

void ku_button_centre(const ku_button *b, lg_layout *l, float *x, float *y) {
	lg_rect r = ku_button_rect(b, l);

	*x = r.x + r.w / 2;
	*y = r.y + r.h / 2;
}

void ku_unpoint(kbdui *ui, int tell) {
	if (tell && ui->pt_part >= 0)
		ku_pane_input(&ui->pl, ku_layout(ui, ui->pt_part), ui->pt_kind, ui->pt_name, KU_IN_POINT_OUT, ui->now);
	ui->pt_part = -1;
	ui->pt_name[0] = 0;
	ui->pt_tint = 0;
}

void ku_focus_forget(kbdui *ui, int part) {
	ku_panes_forget(&ui->pl, part < 0 ? NULL : ku_layout(ui, part));
	if (part < 0 || ui->pt_part == part)
		ku_unpoint(ui, 0);
}

void ku_focus_resolve(kbdui *ui, const char *first) {
	const ku_button *f;
	lg_layout *l;
	int i;

	ui->focus = -1;
	for (i = 0; i < ui->n && ui->focus < 0; ++i)
		if (!strcmp(ui->b[i].name, ui->focus_name))
			ui->focus = i;
	for (i = 0; first && i < ui->n && ui->focus < 0; ++i)
		if (!strcmp(ui->b[i].name, first))
			ui->focus = i;
	if (!ui->n)
		return;
	for (i = 0; i < ui->n && ui->focus < 0; ++i)   // the first the D-pad may have
		if (!ui->b[i].pointer_only)
			ui->focus = i;
	if (ui->focus < 0)
		ui->focus = 0;
	f = &ui->b[ui->focus];
	l = ku_layout(ui, f->part);
	snprintf(ui->focus_name, sizeof(ui->focus_name), "%s", f->name);
	// While it closes or is suspended, nothing is pointed: the Menu re-initialises its pane manager at OK
	// and Cancel, and sendRelease ends the hover. The pointer on no button (KU_PT_OUT): nothing is.
	if (ku_pointing(ui) && ui->pt != KU_PT_OUT && (ui->pt_part != f->part || strcmp(f->name, ui->pt_name))) {
		ku_unpoint(ui, 1);
		// 0: it went Focus-IN with nothing to show it (no file for the pane); -1: no change (a lit toggle).
		ui->pt_tint = ku_pane_input(&ui->pl, l, f->kind, f->name, KU_IN_POINT_IN, ui->now) == 0;
		// Drawn on top from now on, so as it grows it covers its neighbours, and as it shrinks after it
		// is left, until four more have been pointed (the Menu's PaneFifo).
		lg_draw_last(l, f->name);
		ui->pt_part = f->part;
		ui->pt_kind = f->kind;
		ui->pt_since = ui->now;
		ui->pt = KU_PT_ON;
		snprintf(ui->pt_name, sizeof(ui->pt_name), "%s", f->name);
	}
	if (ui->pt_tint && ui->pt_part == f->part && !strcmp(f->name, ui->pt_name))
		lg_tint(l, f->name, KU_FOCUS_TINT);
}

/* ---- The D-pad ----
 *
 * The Wii Menu moves the keys' focus with the pointer only (its D-pad moves
 * the caret); the D-pad's focus is ours, scored as vbagx's GuiNavigate
 * (libgui/GuiLayoutSolver.cpp) on the buttons' rectangles in the plane, so
 * it moves the same at 4:3 and 16:9:
 *
 * - A button is that way when its centre is past the focused button's far
 *   edge (the half-plane beyond it).
 * - Its score is  gap along + KU_NAV_ACROSS * gap across +
 *   KU_NAV_OFF_AXIS * offset of the centres across: the nearest wins, and
 *   the centres only break ties (a wide key under several).
 * - A button in line with the focused one comes first: in the same row
 *   (column), their rectangles overlapping across the move by at least
 *   KU_NAV_IN_LINE of the narrower one. So the strip's next word wins over
 *   the tab just under it, a row of keys touching the next (or the phone
 *   pad's tabs, overlapping by a unit) is not the same row, and the QWERTY
 *   board's rows, staggered by half a key, are columns to each other.
 * - Left or right with no button in line goes on to the next row (right) or
 *   the row before (left) of the focused button's part: its first button
 *   (last, going left). A row is the buttons in line with the nearest one.
 *   Wrapping stays in the part, so the keys' rows follow each other as text
 *   does, and left and right never leave a part but along a row.
 * - Up or down with no button in line takes the best of any that way (the
 *   strip's button over the top row of keys). Up and down do not wrap.
 * - A pointer-only button (the text box's scroll arrows) is never that way,
 *   nor the focus a refresh falls back to. */
#define KU_NAV_ACROSS 4.0f      /* GuiNavigate's weights */
#define KU_NAV_OFF_AXIS 0.01f
#define KU_NAV_IN_LINE 0.25f    /* ours: a quarter key; QWERTY's staggered rows overlap by about half */

/* A rectangle seen along a move: lo-hi along it, lo-hi across, and its centres. */
typedef struct {
	float a0, a1, c0, c1;
} nav_box;

static nav_box nav_of(kbdui *ui, int i, int dx) {
	lg_rect r = ku_button_rect(&ui->b[i], ku_layout(ui, ui->b[i].part));
	nav_box n;

	if (dx) {
		n.a0 = r.x, n.a1 = r.x + r.w, n.c0 = r.y, n.c1 = r.y + r.h;
	} else {
		n.a0 = r.y, n.a1 = r.y + r.h, n.c0 = r.x, n.c1 = r.x + r.w;
	}
	return n;
}

#define MID(lo, hi) (((lo) + (hi)) / 2)

/* The gap between two spans across, 0 when they overlap. */
static float gap_across(const nav_box *p, const nav_box *q) {
	return q->c0 > p->c1 ? q->c0 - p->c1 : p->c0 > q->c1 ? p->c0 - q->c1 : 0;
}

/* p and q are in the same row (column): they overlap across by at least
 * KU_NAV_IN_LINE of the narrower one. */
static int in_line(const nav_box *p, const nav_box *q) {
	float lo = p->c0 > q->c0 ? p->c0 : q->c0, hi = p->c1 < q->c1 ? p->c1 : q->c1;
	float wp = p->c1 - p->c0, wq = q->c1 - q->c0;

	return hi - lo > 0 && hi - lo >= KU_NAV_IN_LINE * (wp < wq ? wp : wq);
}

/* Left or right past the end of a row: the first button of the next row of
 * the focused button's part (s 1), or the last of the row before (s -1). */
static int nav_wrap(kbdui *ui, int s) {
	nav_box f = nav_of(ui, ui->focus, 1), row = f;
	float first = 0;
	int i, nearest = -1, pick = -1;

	for (i = 0; i < ui->n; ++i) {   // the nearest row: the button nearest across, past the focused one's edge
		nav_box b;

		if (i == ui->focus || ui->b[i].part != ui->b[ui->focus].part || ui->b[i].pointer_only)
			continue;
		b = nav_of(ui, i, 1);
		if (s > 0 ? MID(b.c0, b.c1) <= f.c1 : MID(b.c0, b.c1) >= f.c0)
			continue;
		if (nearest < 0 || (s > 0 ? b.c0 < row.c0 : b.c1 > row.c1)) {
			nearest = i;
			row = b;
		}
	}
	for (i = 0; nearest >= 0 && i < ui->n; ++i) {   // its first (last) button
		nav_box b;
		float at;

		if (i == ui->focus || ui->b[i].part != ui->b[ui->focus].part || ui->b[i].pointer_only)
			continue;
		b = nav_of(ui, i, 1);
		if ((s > 0 ? MID(b.c0, b.c1) <= f.c1 : MID(b.c0, b.c1) >= f.c0) || !in_line(&b, &row))
			continue;
		at = MID(b.a0, b.a1);
		if (pick < 0 || (s > 0 ? at < first : at > first)) {
			pick = i;
			first = at;
		}
	}
	return pick;
}

int ku_focus_step(kbdui *ui, int dx, int dy) {
	float best_row = 0, best_any = 0;
	int i, s = dx + dy, row = -1, any = -1;
	nav_box f;

	if (ui->focus < 0 || ui->focus >= ui->n || (dx && dy) || (s != 1 && s != -1))
		return -1;
	f = nav_of(ui, ui->focus, dx);
	for (i = 0; i < ui->n; ++i) {
		nav_box b;
		float along, score;

		if (i == ui->focus || ui->b[i].pointer_only)
			continue;                                    // the focused one, or the pointer's only
		b = nav_of(ui, i, dx);
		if (s > 0 ? MID(b.a0, b.a1) <= f.a1 : MID(b.a0, b.a1) >= f.a0)
			continue;                                    // not past the focused button
		along = s > 0 ? b.a0 - f.a1 : f.a0 - b.a1;
		if (along < 0)
			along = 0;                                   // they overlap along: no gap
		score = along + KU_NAV_ACROSS * gap_across(&f, &b) + KU_NAV_OFF_AXIS * fabsf(MID(b.c0, b.c1) - MID(f.c0, f.c1));
		if (in_line(&f, &b) && (row < 0 || score < best_row)) {
			best_row = score;
			row = i;
		}
		if (any < 0 || score < best_any) {
			best_any = score;
			any = i;
		}
	}
	if (row >= 0)
		return row;
	return dx ? nav_wrap(ui, s) : any;
}

/* The pointer: the last button added is on top. */
int ku_focus_hit(kbdui *ui, float x, float y) {
	int i;

	for (i = 0; i < KBDUI_PARTS; ++i)
		if (ui->open[i] && ui->lay[i].dirty)
			lg_relayout(&ui->lay[i]);
	for (i = ui->n - 1; i >= 0; --i) {
		float sx = x * ui->lay[ui->b[i].part].stretch;

		if (lg_hit(ui->b[i].hit, sx, y) && (!ui->b[i].within || lg_hit(ui->b[i].within, sx, y)))
			return i;
	}
	return -1;
}
