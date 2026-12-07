/*
 * ku_strip.c - kbdui's candidate strip (fs_VK_predictInput_a), after the Wii
 * Menu's candidate box (textinput::candidatebox, tiCandidateBox.cpp): the
 * predicted words on one line in the text area, each as wide as its text,
 * the chosen one red; the arrows, shown only when there is more that way,
 * scroll a page in 15 frames, and A held on one scrolls on; a word is pointed
 * only inside the text area; and the prediction on/off button beside it,
 * appearing and going away with the file's own animations. The words are our
 * addition (sdk/kbd's prediction); the Wii fills the same panes from eZiText.
 * Public domain.
 */

#include <stdio.h>
#include <string.h>

#include "ku_int.h"

#define P KBDUI_PART_STRIP

#define FILE_NORMAL "fs_VK_predictInput_a_normal"
#define FILE_ON "fs_VK_predictInput_a_predict_ON"
#define FILE_OFF "fs_VK_predictInput_a_Predict_OFF"
#define FILE_BUTTON_PUSHED "fs_VK_predictInput_a_OnOffButton_Pushed"

#define AREA "N_prdcTextArea"
#define TEXTS "N_prdc_Texts"
#define WORD "T_prdc_Text_%02d"
#define ARROW_LEFT "P_prdc_scrl_Left"
#define ARROW_RIGHT "P_prdc_scrl_Rght"

/* Word pane i shows candidate i: the file's ring of 20 holds every list. */
#if KBD_CANDIDATES > KU_STRIP_WORDS
#error "more candidates than the strip has word panes"
#endif

/* The file's text is white; the Wii colours the words in code. The chosen
 * word is red (recording 2026-11-27); the others a dark slate (ours). A
 * focused word is reddened by the file's own Focus-IN. */
#define WORD_RGBA 0x2A4A5CFFu
#define CHOSEN_RGBA 0xE01820FFu

/* A word the font cannot measure takes this width; a measured one narrower
 * than the minimum is taken as unmeasured. Each word's box is a little
 * wider than its text so the last glyph is not cut. */
#define WORD_W_DEFAULT 40.0f
#define WORD_W_MIN 8.0f
#define WORD_BOX_PAD 4.0f
/* A caret position past any word's end: the word's full width. */
#define WORD_END 1000

/* Holding A on an arrow: the pointed time's frames that do not scroll. */
#define REPEAT_FRAMES 20

/* The font's space mark, for a candidate's leading space. */
#define SPACE_MARK 0xE057u

/* The panes the US strip does not use: the scroll bar's back, the Japanese
 * and Chinese buttons. */
static const char *const hidden[] = { "P_scrollBtn_back", "P_JPOffBtn", "P_CNOffBtn", "P_CNOnBtn" };

/* ---- The line (pure) ---- */

void ku_strip_lay(const float *w, int n, int base, float offset, float area, float margin, ku_strip_line *out) {
	float x = offset;
	int c = base;

	while (x > 0 && c > 0) {
		--c;
		x -= margin + w[c];
		out->x[c] = x;
	}
	out->begin = c;
	for (x = offset, c = base; x < area && c < n; ++c) {
		out->x[c] = x;
		x += w[c] + margin;
	}
	out->end = c - 1;
	// The last is whole when it ends inside the area, or when it is the only one.
	out->whole = x - margin <= area || out->end == out->begin ? out->end : out->end - 1;
}

int ku_strip_next_page(const float *w, int n, int base, float area, float margin) {
	float right = -margin;
	int i = base;

	while (right <= area) {
		if (i >= n)
			return -1;
		right += margin + w[i++];
	}
	if (i - 1 == base)
		++i;   // the first word alone is wider than the area
	return i - 1 < n ? i - 1 : -1;
}

int ku_strip_prev_page(const float *w, int n, int base, float area, float margin) {
	float left = -margin;
	int i = base - 1;

	(void) n;
	while (left <= area) {
		if (i < 0)
			return 0;
		left += margin + w[i--];
	}
	if (i + 2 == base)
		--i;   // the word before alone is wider than the area
	return i + 2;
}

/* ---- The words ---- */

/* The Menu's widthScale (608 / the screen's width): a word keeps its width on
 * the screen while the area's frame stretches with it at 16:9. */
static float width_scale(const lg_layout *l) {
	return LG_SCREEN_W_4X3 / lg_screen_width(l->aspect);
}

/* GetMargin_: 10 on a screen wider than 700, else 20, in the area's units. */
static float margin_of(const lg_layout *l) {
	return lg_screen_width(l->aspect) > 700.0f ? KU_STRIP_MARGIN_16X9 : KU_STRIP_MARGIN_4X3;
}

/* A candidate as the strip writes it: a leading space (U+0020 or U+3000)
 * becomes the font's space mark, U+E057, and only that one
 * (Candidates::updateCandidate, tiCandidateBox.cpp:187-195). */
static void shown_word(const char *word, char *out, size_t size) {
	uint32_t cp = 0;
	int n = *word ? lg_utf8_get(word, &cp) : 0;

	if (n && (cp == 0x20 || cp == 0x3000)) {
		char mark[4];
		int m = lg_utf8_put(SPACE_MARK, mark);

		snprintf(out, size, "%.*s%s", m, mark, word + n);
	} else {
		snprintf(out, size, "%s", word);
	}
}

/* The candidates are not those laid out. */
static int stale(const kbdui *ui) {
	char s[KU_STRIP_WORD_BYTES];
	int c;

	if (ui->k.cands != ui->strip.count)
		return 1;
	for (c = 0; c < ui->k.cands; ++c) {
		shown_word(ui->k.cand[c].word, s, sizeof(s));
		if (strcmp(s, ui->strip.shown[c]))
			return 1;
	}
	return 0;
}

/* A word's width as the font draws it, by the text's own caret, in the word
 * pane's own units (the caret is on the screen: its X scale divided out). */
static float word_width(kbdui *ui, lg_layout *l, const lg_pane *p) {
	lg_rect r0, r1;

	if (ui->art->caret && p->m[0] > 0 && !ui->art->caret(ui->art->caret_ctx, l, p->p.name, 0, &r0) &&
			!ui->art->caret(ui->art->caret_ctx, l, p->p.name, WORD_END, &r1) && (r1.x - r0.x) / p->m[0] > WORD_W_MIN)
		return (r1.x - r0.x) / p->m[0];
	return WORD_W_DEFAULT;
}

/* A new list (LayoutByNW4R::updateCandidate): each word written and measured
 * in its pane (calcStringWidth's sum of the glyphs, by the font's caret
 * here), and the line starts again at the first word, any scroll stopped. */
static void relist(kbdui *ui, lg_layout *l) {
	float scale = width_scale(l);
	int c;

	ui->strip.count = ui->k.cands;
	for (c = 0; c < ui->k.cands; ++c) {
		char nm[KU_NAME];
		const lg_pane *p;

		shown_word(ui->k.cand[c].word, ui->strip.shown[c], sizeof(ui->strip.shown[c]));
		snprintf(nm, sizeof(nm), WORD, c);
		lg_text(l, nm, ui->strip.shown[c]);
		lg_relayout(l);
		p = lg_find(l, nm);
		ui->strip.w[c] = (p ? word_width(ui, l, p) : WORD_W_DEFAULT) * scale;
	}
	ui->strip.base = 0;
	ui->strip.offset = 0;
	ui->strip.scroll.on = 0;
}

static const char *const arrow_name[2] = { ARROW_LEFT, ARROW_RIGHT };

/* The line from the base at the scroll's offset, and the arrows, each shown
 * only when there is more that way (updateDisplay, tiCandidateBox.cpp:569-587:
 * CanLeftScroll, a word before the base; CanRightScroll, a word after the
 * last whole one). The arrows are set at rest only: during a scroll they stay
 * as they were, and change when it ends. A focused arrow that goes gives the
 * focus to the word beside it (the last on the line, or the first), so the
 * D-pad stays in the strip; A held on it then repeats nothing. */
static void lay(kbdui *ui, lg_layout *l) {
	ku_strip_line *line = &ui->strip.line;
	int shown[2], d;

	ku_strip_lay(ui->strip.w, ui->strip.count, ui->strip.base, ui->strip.offset, KU_STRIP_W, margin_of(l), line);
	if (!ui->strip.scroll.on) {
		ui->strip.left = ui->strip.base > 0;
		ui->strip.right = line->whole < ui->strip.count - 1;
	}
	shown[0] = ui->strip.left;
	shown[1] = ui->strip.right;
	for (d = 0; d < 2; ++d)
		if (!shown[d] && ui->strip.count && !strcmp(ui->focus_name, arrow_name[d]))
			snprintf(ui->focus_name, sizeof(ui->focus_name), WORD, d ? line->end : line->begin);
}

/* The arrows shown are buttons, the others hidden. */
static void arrows(kbdui *ui, lg_layout *l) {
	int d;

	for (d = 1; d >= 0; --d) {
		if (d ? ui->strip.right : ui->strip.left)
			ku_button_add(ui, P, arrow_name[d], KU_K_STRIP_BUTTON, KU_PRESS_CAND_PAGE, d ? 1 : -1);
		else
			lg_hide(l, arrow_name[d], 1);
	}
}

/* Each word's pane on the line placed and coloured; the words seen in the
 * area are buttons, cut to it. The area (KU_STRIP_LEFT, KU_STRIP_W) is in the
 * words' parent's frame. */
static void words(kbdui *ui, lg_layout *l) {
	float scale = width_scale(l);
	const ku_strip_line *line = &ui->strip.line;
	lg_pane *area = lg_find(l, AREA);
	int i;

	for (i = 0; i < KU_STRIP_WORDS; ++i) {
		char nm[KU_NAME];
		float w = i < ui->strip.count ? ui->strip.w[i] : 0;
		ku_button *b;

		snprintf(nm, sizeof(nm), WORD, i);
		if (i >= ui->strip.count || i < line->begin || i > line->end || line->x[i] + w <= 0) {
			lg_hide(l, nm, 1);
			continue;
		}
		lg_text(l, nm, ui->strip.shown[i]);
		lg_place(l, nm, KU_STRIP_LEFT + line->x[i] + w / 2, 0, w / scale + WORD_BOX_PAD);
		if (ui->modal >= 0 || ui->pt_out || strcmp(ui->focus_name, nm))   // pt_out: the pointer left it
			lg_tint(l, nm, i == ui->k.choice ? CHOSEN_RGBA : WORD_RGBA);
		b = ku_button_add(ui, P, nm, KU_K_STRIP_WORD, KU_PRESS_CANDIDATE, i);
		if (b)
			b->within = area;
	}
}

/* ---- Scrolling ---- */

/* StartScrollToIdx (:1264-1285): the line slides until candidate idx is the
 * first, from where it is now; the base moves when the scroll ends. */
static void scroll_to(kbdui *ui, lg_layout *l, int idx) {
	float m = margin_of(l), to = 0;
	int c;

	for (c = ui->strip.base; c < idx; ++c)
		to -= m + ui->strip.w[c];
	for (c = ui->strip.base - 1; c >= idx; --c)
		to += m + ui->strip.w[c];
	ui->strip.scroll = (ku_strip_scroll) { 1, ui->now, ui->strip.offset, to, idx - ui->strip.base };
}

/* A press scrolls at rest only (the busy hook keeps presses out while a
 * scroll runs, as the Menu's isInScroll does), so the offset is 0 here and
 * StartRight/LeftPageScroll's going back to the base mid-scroll never comes. */
int ku_strip_page(kbdui *ui, int dir) {
	lg_layout *l = ku_layout(ui, P);
	int idx;

	if (!l || ui->strip.scroll.on)
		return KBD_EV_NONE;
	if (dir > 0) {
		if (ui->strip.line.whole >= ui->strip.count - 1)
			return KBD_EV_NONE;
		idx = ku_strip_next_page(ui->strip.w, ui->strip.count, ui->strip.base, KU_STRIP_W, margin_of(l));
	} else {
		if (ui->strip.base <= 0)
			return KBD_EV_NONE;
		idx = ku_strip_prev_page(ui->strip.w, ui->strip.count, ui->strip.base, KU_STRIP_W, margin_of(l));
	}
	if (idx < 0 || idx == ui->strip.base)
		return KBD_EV_NONE;
	scroll_to(ui, l, idx);
	return KBD_EV_CHANGED;
}

int ku_strip_repeat(const kbdui *ui) {
	int frames = (int) ((ui->now - ui->pt_since) * KU_FRAMES_PER_MS);

	return !ui->strip.scroll.on && frames % REPEAT_FRAMES != 0;
}

static int busy(const kbdui *ui) {
	return ui->strip.scroll.on;
}

/* Each update: a new list lays the line out again; a scroll moves the line
 * (util::Animation from one offset to the other in 15 frames: getValue,
 * 4.3U 0x8141F30C, calls hermiteInterporation with both slopes 0, the
 * smoothstep ku_ease, as the text box's scroll) and at its end moves the
 * base (UITextArea::onAnmEvent). */
static int tick(kbdui *ui) {
	ku_strip_scroll *s = &ui->strip.scroll;
	float f;

	if (stale(ui))
		return 1;
	if (!s->on)
		return 0;
	f = (ui->now - s->t0) * KU_FRAMES_PER_MS;
	if (f >= KU_STRIP_SCROLL_FRAMES) {
		s->on = 0;
		ui->strip.base = ui->strip.base + s->diff < 0 ? 0 : ui->strip.base + s->diff;
		ui->strip.offset = 0;
	} else {
		ui->strip.offset = s->from + (s->to - s->from) * ku_ease(f / KU_STRIP_SCROLL_FRAMES);
	}
	return 1;
}

/* ---- The part ---- */

/* The strip at rest (prediction on), appearing, or going away. rest: no
 * motion, as after a new board. */
static void play(kbdui *ui, lg_layout *l, int rest) {
	int on = ui->k.predict;

	if (!rest) {
		// The strip's panes start again from the file: the button's red goes.
		lg_anim_clear(l);
		ku_focus_forget(ui, P);
	}
	if (!on && rest)
		ku_settle(&ui->pl, l, FILE_OFF, NULL, NULL);   // already gone
	else
		ku_play(&ui->pl, l, !on ? FILE_OFF : rest ? FILE_NORMAL : FILE_ON, NULL, NULL, ui->now);
	if (!on) {
		// The strip is off: the button stays red, as its Pushed animation ends.
		ku_settle(&ui->pl, l, FILE_BUTTON_PUSHED, "P_OnBtn", NULL);
		ku_settle(&ui->pl, l, FILE_BUTTON_PUSHED, "P_OffBtn", NULL);
	}
	ui->strip.last_predict = on;
}

static void sync(kbdui *ui, int fresh) {
	lg_layout *l = ku_layout(ui, P);
	const kbd *k = &ui->k;

	if (fresh)
		play(ui, l, 1);
	else if (k->predict != ui->strip.last_predict)
		play(ui, l, 0);
	if (stale(ui))
		relist(ui, l);
	lay(ui, l);
	words(ui, l);
	arrows(ui, l);
	ku_hide_all(l, hidden, (int) (sizeof(hidden) / sizeof(hidden[0])));
	lg_hide(l, k->predict ? "P_OnBtn" : "P_OffBtn", 1);
	ku_button_add(ui, P, "W_OnOff_Area", KU_K_STRIP_BUTTON, KU_PRESS_ACTION, KBD_PREDICT);
	// The words inside the text area across (UITextArea::Draw's scissor); at rest the pointed one is drawn
	// after them inside only the area's right edge, so it grows over the window to its left. While the line
	// scrolls the Menu draws every word in the area alone.
	lg_clip(l, TEXTS, AREA, LG_CLIP_X, ui->strip.scroll.on ? LG_CLIP_X : LG_CLIP_RIGHT);
}

int kbdui_strip(const kbdui *ui, kbdui_strip_info *out) {
	memset(out, 0, sizeof(*out));
	if (ui->state == KBDUI_HIDDEN || !ku_part_shown(ui, P))
		return -1;
	out->count = ui->strip.count;
	out->first = ui->strip.base;
	out->last = ui->strip.count ? ui->strip.line.end : -1;
	out->whole = ui->strip.count ? ui->strip.line.whole : -1;
	out->left = ui->strip.left;
	out->right = ui->strip.right;
	out->scrolling = ui->strip.scroll.on;
	out->offset = ui->strip.offset;
	return 0;
}

const ku_part ku_part_strip = {
	.name = "strip",
	.layout = "fs_VK_predictInput_a",
	.opaque = 1,          // drawn as its Fade_IN leaves it
	.sync = sync,
	.tick = tick,
	.busy = busy,
};
