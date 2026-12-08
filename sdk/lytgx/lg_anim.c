/*
 * lg_anim.c - playing a layout animation (BRLAN) on a layout (lytgx.h).
 * Public domain. Pure C99, tested on a PC (tests/host/test_lytgx.py).
 *
 * lg_anim_bind matches the file's entries to panes once. lg_anim_frame
 * evaluates every curve of the bound entries at a frame and stores the value
 * in the pane's lg_pane_anim; lg_tree.c's layout puts it over the file's
 * value. Only what is played is evaluated: a key's own Focus-IN is bound
 * with one pane, so it costs a handful of curves.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lytgx.h"

struct lg_anim {
	lg_layout *l;
	wf_anim a;
	int n;
	int *entry;              /* the bound entries' numbers in the file */
	int *pane;               /* and their panes */
	uint64_t skip;           /* lg_anim_skip */
};

/* The pane whose material is called name (the pane called so first). */
static int material_pane(const lg_layout *l, const char *name) {
	int i, same = -1;
	wf_material m;

	for (i = 0; i < l->count; ++i) {
		const lg_pane *p = &l->pane[i];

		if (p->p.material < 0 || p->p.kind == WF_TXT)
			continue;
		if (!strcmp(p->p.name, name)) {
			same = i;
			if (wf_lyt_material(&l->lyt, p->p.material, &m) == WF_OK && !strcmp(m.name, name))
				return i;
		}
	}
	for (i = 0; i < l->count; ++i)
		if (l->pane[i].p.material >= 0 && l->pane[i].p.kind != WF_TXT &&
				wf_lyt_material(&l->lyt, l->pane[i].p.material, &m) == WF_OK && !strcmp(m.name, name))
			return i;
	return same;
}

typedef struct {
	const wf_u8 *arc;
	const uint8_t *d;        /* NULL: not in the archive */
	uint32_t n;
	char name[112];
} anim_file;

/* arc/anim/NAME.brlan, looked up in the archive once per layout (l->anims,
 * freed by lg_close): wf_u8_find walks the whole archive, about 0.57 ms on a
 * Wii, and kbdui binds on every focus move. */
static const uint8_t *anim_find(lg_layout *l, const wf_u8 *arc, const char *name, uint32_t *n) {
	anim_file *f = l->anims;
	char path[128];
	const uint8_t *d;
	int i;

	for (i = 0; i < l->anims_n; ++i)
		if (f[i].arc == arc && !strcmp(f[i].name, name)) {
			*n = f[i].n;
			return f[i].d;
		}
	++lg_count.anim_finds;
	snprintf(path, sizeof(path), "arc/anim/%s.brlan", name);
	if (wf_u8_find(arc, path, &d, n) != WF_OK) {
		d = NULL;
		*n = 0;
	}
	if (strlen(name) < sizeof(f->name) && (f = realloc(l->anims, (i + 1) * sizeof(*f)))) {
		l->anims = f;
		f[i].arc = arc;
		f[i].d = d;
		f[i].n = *n;
		strcpy(f[i].name, name);
		++l->anims_n;
	}
	return d;
}

static lg_anim *bind(lg_layout *l, const wf_u8 *arc, const char *name, const char *only, int as) {
	const uint8_t *d;
	uint32_t n;
	lg_anim *a;
	wf_anim_ent e;
	int i;

	if (!l->count || !(d = anim_find(l, arc, name, &n)) || !(a = calloc(1, sizeof(*a))))
		return NULL;
	if (wf_anim_open(&a->a, d, n) != WF_OK || !a->a.entries ||
			!(a->entry = calloc(a->a.entries, sizeof(int))) || !(a->pane = calloc(a->a.entries, sizeof(int)))) {
		lg_anim_free(a);
		return NULL;
	}
	a->l = l;
	for (i = 0; i < a->a.entries; ++i) {
		int pane;

		if (wf_anim_entry(&a->a, i, &e) != WF_OK || (only && strcmp(e.name, only)))
			continue;
		if (as >= 0) {
			pane = as;   /* a template's entry, played on another pane */
		} else if (e.material) {
			pane = material_pane(l, e.name);
		} else {
			const lg_pane *p = lg_find(l, e.name);

			pane = p ? (int) (p - l->pane) : -1;
		}
		if (pane < 0)
			continue;
		a->entry[a->n] = i;
		a->pane[a->n++] = pane;
	}
	if (!a->n) {
		lg_anim_free(a);
		return NULL;
	}
	return a;
}

lg_anim *lg_anim_bind(lg_layout *l, const wf_u8 *arc, const char *name, const char *only) {
	return bind(l, arc, name, only, -1);
}

lg_anim *lg_anim_bind_as(lg_layout *l, const wf_u8 *arc, const char *name, const char *entry, const char *pane) {
	const lg_pane *p = lg_find(l, pane);

	return p && entry ? bind(l, arc, name, entry, (int) (p - l->pane)) : NULL;
}

void lg_anim_free(lg_anim *a) {
	if (!a)
		return;
	free(a->entry);
	free(a->pane);
	free(a);
}

void lg_anim_skip(lg_anim *a, uint64_t slots) {
	if (a)
		a->skip = slots;
}

int lg_anim_frames(const lg_anim *a) {
	return a ? a->a.frames : 0;
}

/* Where a curve's value goes in lg_pane_anim: the slot, or -1. */
static int slot(const wf_anim_crv *c, int material) {
	if (!strcmp(c->tag, "RLPA"))
		return c->target >= 0 && c->target < 10 ? c->target : -1;
	if (!strcmp(c->tag, "RLVC"))
		return c->target >= 0 && c->target < 16 ? 11 + c->target : c->target == 16 ? 10 : -1;
	if (!strcmp(c->tag, "RLMC") && material)
		return c->target >= 4 && c->target < 12 ? 27 + c->target - 4 : -1;
	return -1;
}

void lg_anim_frame(lg_anim *a, float frame) {
	int i, k;

	if (!a)
		return;
	for (i = 0; i < a->n; ++i) {
		lg_pane *p = &a->l->pane[a->pane[i]];
		wf_anim_ent e;
		wf_anim_crv c;

		if (wf_anim_entry(&a->a, a->entry[i], &e) != WF_OK)
			continue;
		for (k = 0; k < e.curves; ++k) {
			int s;
			float v;

			if (wf_anim_curve(&a->a, &e, k, &c) != WF_OK)
				continue;
			v = wf_anim_eval(&c, frame);
			if (!strcmp(c.tag, "RLVI")) {
				if (!p->an && !(p->an = calloc(1, sizeof(*p->an))))
					continue;
				p->an->vis = v >= 0.5f;
				continue;
			}
			if ((s = slot(&c, e.material)) < 0 || (a->skip >> s & 1))
				continue;
			if (!p->an) {
				if (!(p->an = calloc(1, sizeof(*p->an))))
					continue;
				p->an->vis = -1;
			}
			p->an->v[s] = v;
			p->an->set |= (uint64_t) 1 << s;
		}
	}
	a->l->dirty = 1;
}

void lg_anim_clear(lg_layout *l) {
	int i;

	for (i = 0; i < l->count; ++i) {
		free(l->pane[i].an);
		l->pane[i].an = NULL;
	}
	l->dirty = 1;
}
