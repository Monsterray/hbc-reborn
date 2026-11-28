/*
 * ku_focus.c - kbdui's buttons and focus: B_ hit panes paired with their
 * visuals, the focus found again after a refresh, the D-pad and the pointer.
 * Public domain.
 */

#include <stdio.h>
#include <string.h>

#include "ku_int.h"

/* The Wii Menu pairs a hit pane B_x with its visual P_x or W_x by swapping
 * the first letter (tiNw4rManager). The hit pane of visual `name`, or NULL. */
static lg_pane *hit_pane(lg_layout *l, const char *name) {
	char b[KU_NAME];

	if ((name[0] != 'P' && name[0] != 'W') || name[1] != '_')
		return NULL;
	snprintf(b, sizeof(b), "B%s", name + 1);
	return lg_find(l, b);
}

void ku_button_add(kbdui *ui, int part, const char *name, int kind, ku_press press, int arg) {
	lg_layout *l = ku_layout(ui, part);
	lg_pane *p;
	ku_button *b;

	if ((ui->modal >= 0 && part != ui->modal) || !l || ui->n >= KU_BUTTONS || !(p = lg_find(l, name)))
		return;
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
}

void ku_button_addf(kbdui *ui, int part, const char *fmt, int i, int kind, ku_press press, int arg) {
	char name[KU_NAME];

	snprintf(name, sizeof(name), fmt, i);
	ku_button_add(ui, part, name, kind, press, arg);
}

void ku_button_centre(const ku_button *b, lg_layout *l, float *x, float *y) {
	lg_rect r;

	lg_relayout(l);
	r = ku_plane_rect(l, lg_pane_rect(b->vis));
	*x = r.x + r.w / 2;
	*y = r.y + r.h / 2;
}

void ku_focus_forget(kbdui *ui, int part) {
	if (part < 0 || ui->fa_part == part) {
		ui->fa_part = -1;
		ui->fa_name[0] = 0;
	}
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
	if (ui->focus < 0)
		ui->focus = 0;
	f = &ui->b[ui->focus];
	l = ku_layout(ui, f->part);
	snprintf(ui->focus_name, sizeof(ui->focus_name), "%s", f->name);
	if (ui->fa_part != f->part || strcmp(f->name, ui->fa_name)) {
		if (ui->fa_part >= 0)
			ku_pane_event(&ui->pl, ku_layout(ui, ui->fa_part), ui->fa_kind, ui->fa_name, KU_EV_FOCUS_OUT, ui->now);
		ui->fa_ok = ku_pane_event(&ui->pl, l, f->kind, f->name, KU_EV_FOCUS_IN, ui->now);
		ui->fa_part = f->part;
		ui->fa_kind = f->kind;
		snprintf(ui->fa_name, sizeof(ui->fa_name), "%s", f->name);
	}
	if (!ui->fa_ok)
		lg_tint(l, f->name, KU_FOCUS_TINT);
}

/* The D-pad: among the buttons that way (more than a unit along it), the
 * one with the least distance along plus distance across, in the plane, so
 * it moves the same at 4:3 and 16:9. */
int ku_focus_step(kbdui *ui, int dx, int dy) {
	float fx, fy, best = 1e9f;
	int i, pick = -1;

	if (ui->focus < 0)
		return -1;
	ku_button_centre(&ui->b[ui->focus], ku_layout(ui, ui->b[ui->focus].part), &fx, &fy);
	for (i = 0; i < ui->n; ++i) {
		float x, y, along, across;

		if (i == ui->focus)
			continue;
		ku_button_centre(&ui->b[i], ku_layout(ui, ui->b[i].part), &x, &y);
		x -= fx;
		y -= fy;
		along = x * dx + y * dy;
		across = x * dy - y * dx;
		if (along <= 1)
			continue;
		if (across < 0)
			across = -across;
		if (along + across < best) {
			best = along + across;
			pick = i;
		}
	}
	return pick;
}

/* The pointer: the last button added is on top. */
int ku_focus_hit(kbdui *ui, float x, float y) {
	int i;

	for (i = 0; i < KBDUI_PARTS; ++i)
		if (ui->open[i])
			lg_relayout(&ui->lay[i]);
	for (i = ui->n - 1; i >= 0; --i)
		if (lg_hit(ui->b[i].hit, x * ui->lay[ui->b[i].part].stretch, y))
			return i;
	return -1;
}
