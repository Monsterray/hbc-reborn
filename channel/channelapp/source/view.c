#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>

#include <ogcsys.h>

#include "../config.h"
#include "controls.h"
#include "devfile.h"
#include "transfer_arc.h"
#include "xml.h"
#include "i18n.h"
#include "font.h"
#include <ogc/lwp_watchdog.h>
#include "theme.h"
#include "cursors.h"
#include "widgets.h"
#include "bubbles.h"
#include "panic.h"
#include "avatar.h"
#include "bootscreen.h"
#include "../../../sdk/hbc_agent/hbc_agent.h"
#include "view.h"

#define FOCUS_FLAGS (WF_VISIBLE | WF_ENABLED | WF_FOCUSABLE)
#define CURSOR_FLAGS (WF_VISIBLE | WF_ENABLED)

// HBC's rumble pulse is the Wii Menu's (4.3U, its controller code). The
// request picks the controller and notes the time; the motor starts at the
// next frame and runs until 7/120 s (58.3 ms) from the request (about 3
// frames at 60 Hz, 2 at 50 Hz), then rests until the pulse's period
// (VIEW_RUMBLE_BUTTON_MS, VIEW_RUMBLE_KEYBOARD_MS) is over; no new pulse
// starts before. A pressed during a pulse stops the motor at once and keeps
// the next one away until RUMBLE_A_MS from the request. Measured with the
// time base, not in frames, and checked once a frame in view_plot, as the
// Menu does.
#define RUMBLE_ON_120THS 7
#define RUMBLE_A_MS 300

u8 *cursor_data;
u32 cursor_data_size;
u8 *cursor_shade_data;
u32 cursor_shade_data_size;

static gfx_queue_entry entry_bg;
static gfx_queue_entry entry_logo;
static bool logo_shown = true;
static bool avatar_shown = true;
static const gfx_queue_entry *under_entry;
static gfx_queue_entry entry_throbber;

static gfx_entity gradient_subview;
static gfx_queue_entry entry_subview;

static bool cursor_enabled;
static bool rumble_enabled;
static bool throbber_enabled;

static gfx_queue_entry cur[2];

// The pulse asked for, running or resting: its request's time, its period
// (0: none), its motors, and whether they are still to start.
static u64 rumble_start;
static u32 rumble_period_ms;
static controls_motors rumble_motors;
static bool rumble_pending;

bool view_bubbles = false;

void view_init (void) {
	cursor_enabled = false;
	rumble_enabled = (CONF_GetPadMotorMode() == 0) ? 0 : 1;
	throbber_enabled = false;

	view_theme_reinit();
	bubbles_init();
}

void view_deinit (void) {
	cursor_enabled = false;
	bubbles_deinit();
}

void view_theme_reinit(void) {
	gfx_qe_entity(&entry_bg, theme_gfx[THEME_BACKGROUND],
					0, 0, -3, COL_DEFAULT);
	gfx_qe_entity(&entry_logo, theme_gfx[THEME_LOGO], 0, 416, 0, COL_DEFAULT);
	gfx_qe_entity(&entry_throbber, theme_gfx[THEME_THROBBER],
					(view_width - theme_gfx[THEME_THROBBER]->w) / 2,
					(view_height - theme_gfx[THEME_THROBBER]->h) / 2,
					0, COL_DEFAULT);
}

view * view_new (u8 widget_count, const view *sub_view, s16 x, s16 y, s16 z,
				 u32 drag_btn) {
	view *v;

	v = (view *) pmalloc (sizeof (view));
	memset (v, 0, sizeof (view));

	v->coords.x = x;
	v->coords.y = y;
	v->coords.z = z;
	gfx_qe_origin_push (&v->qe_coords_push, &v->coords);
	gfx_qe_origin_pop (&v->qe_coords_pop);

	v->widget_count = widget_count;

	v->widgets = (widget *) pmalloc (widget_count * sizeof (widget));
	memset (v->widgets, 0, widget_count * sizeof (widget));

	v->sub_view = sub_view;

	v->focus = -1;
	v->cursor = -1;

	v->drag = false;
	v->drag_btn = drag_btn;

	return v;
}

void view_free (view *v) {
	u8 i;

	if (!v)
		return;

	for (i = 0; i < v->widget_count; ++i)
		widget_free(&v->widgets[i]);

	free(v->widgets);
	free(v);
}

static void view_push_view (const view *v, u32 subview_alpha) {
	int i, j;
	widget *w;
	widget_layer *l;
	u32 f;

	if (v->sub_view) {
		view_push_view (v->sub_view, false);
		gfx_gen_gradient (&gradient_subview, view_width + 10,
							view_height + 10, subview_alpha,
							subview_alpha, subview_alpha, subview_alpha);

		gfx_qe_entity (&entry_subview, &gradient_subview, -5, -5,
						v->coords.z - 1, COL_DEFAULT);

		gfx_frame_push (&entry_subview, 1);
	}

	gfx_frame_push (&v->qe_coords_push, 1);

	for (i = 0; i < v->widget_count; ++i) {
		w = &v->widgets[i];

		if (w->flags & WF_VISIBLE) {
			gfx_frame_push (&w->qe_coords_push, 1);
			for (j = 0; j < w->layer_count; ++j) {
				l = &w->layers[j];

				if (l->flags) {
					f = w->flags ^ l->flags_invert;
					f = f & l->flags & WF_FLAGS_MASK;

					if (!f)
						continue;

					if (l->flags & WF_FLAGS_AND &&
							f != (l->flags & WF_FLAGS_MASK))
						continue;
				}

				gfx_frame_push (w->layers[j].gfx_entries,
								w->layers[j].gfx_entry_count);
			}

			gfx_frame_push (&w->qe_coords_pop, 1);
		}
	}

	gfx_frame_push (&v->qe_coords_pop, 1);
}

// A name too wide for the transfer line: each HBC start picks one way,
// at random, to show it (HBCS "transfer_style").
enum { NAME_SCROLL, NAME_BOUNCE, NAME_TRUNCATE };
static int name_style = -1;
static const char *name_styles[] = { "scroll", "bounce", "truncate" };

const char *view_transfer_style(void) {
	return name_style < 0 ? "none" : name_styles[name_style];
}

bool view_force_transfer_style(const char *style) {
	int i;

	for (i = 0; i < 3; ++i)
		if (!strcmp(style, name_styles[i])) {
			name_style = i;
			return true;
		}
	return false;
}

#define LINE_W 360
#define LINE_ARC_W (TRANSFER_ARC_SIZE + 16)   // the progress circle and the gap before it
#define NAME_STEP_MS 133   // per character the name moves
#define NAME_HOLD_MS 1000  // at the start of each name, and at a bounce's ends

static bool line_fits(const char *s, int width) {
	return font_get_char_count(FONT_LABEL, s, width) == font_get_char_count(FONT_LABEL, s, 0xffff);
}

// Bytes of s that start a character, so a window never splits UTF-8.
static int char_start(const char *s, int i) {
	while (i > 0 && (s[i] & 0xc0) == 0x80)
		--i;
	return i;
}

// The part of name to show ms after it first showed, at most room bytes,
// into out. A bounce travels span characters: to where the rest of the
// name fits, so it ends on the name's last letter, and its path stays the
// same when room narrows for wide letters on the way.
static void name_window(char *out, int size, const char *name, int span, int room, u32 ms) {
	int len = strlen(name), off = 0;
	u32 move;
	char ring[2 * DEVFILE_PATH_MAX + 4];

	if (name_style == NAME_TRUNCATE) {
		snprintf(out, size, "%.*s...", char_start(name, room > 3 ? room - 3 : 0), name);
		return;
	}
	if (name_style == NAME_SCROLL) {
		// A second at the start, then round and round, three spaces between
		// the end and the start again.
		snprintf(ring, sizeof(ring), "%s   %s", name, name);
		move = ms < NAME_HOLD_MS ? 0 : (ms - NAME_HOLD_MS) / NAME_STEP_MS;
		off = char_start(ring, move % (len + 3));
		snprintf(out, size, "%.*s", char_start(ring + off, room), ring + off);
		return;
	}
	// Bounce: a second at the start, to the end, a second there, and back.
	move = span * NAME_STEP_MS;
	ms %= 2 * (NAME_HOLD_MS + move);
	off = ms < NAME_HOLD_MS ? 0 :
		  ms < NAME_HOLD_MS + move ? (ms - NAME_HOLD_MS) / NAME_STEP_MS :
		  ms < 2 * NAME_HOLD_MS + move ? span :
		  span - (ms - 2 * NAME_HOLD_MS - move) / NAME_STEP_MS;
	off = char_start(name, off);
	snprintf(out, size, "%.*s", char_start(name + off, room), name + off);
}

// What hbc.py is moving, at the bottom right of every screen, so a transfer
// in the background shows: "Receiving ridgerac/boot.dol 42%". With Options:
// Transfer progress on the circle, a progress circle takes the percentage's
// place at the right end of the line.
static void transfer_line(void) {
	static gfx_queue_entry glyphs[64], pct_glyphs[8], arc_entry;
	static gfx_entity arc;
	static u8 arc_pixels[TRANSFER_ARC_SIZE * TRANSFER_ARC_SIZE * 4] ATTRIBUTE_ALIGN(32);
	static char shown[144], fitted[DEVFILE_PATH_MAX + 3];
	static int count, pct_count, room, span;
	static int arc_filled = -1, arc_start = -1;   // what arc_pixels shows
	static u64 since;   // when this name first showed
	char line[128] = "", part[64], pct[8] = "", key[144];
	char identity[DEVFILE_PATH_MAX + 3];   // the direction, style and name room is for
	bool circle = settings.progress_arc;
	bool split = false;   // a long name: the percentage drawn on its own
	// What the line leaves room for at its right end, and how wide it is.
	const char *tail = circle ? "" : "  100%";
	int width = circle ? LINE_W - LINE_ARC_W : LINE_W;
	const char *name, *verb;
	u32 done, total;
	char dir = devfile_progress(&name, &done, &total);
	// Left of the USB Gecko and network icons (browser.c), on their line.
	u16 x = view_width - 40 - theme_gfx[THEME_GECKO_ACTIVE]->w -
			theme_gfx[THEME_LAN_ACTIVE]->w - LINE_W;
	u16 y = 412 + theme_gfx[THEME_LAN_ACTIVE]->h / 2;

	if (name_style < 0)
		name_style = (u32) gettime() % 3;   // this start's pick
	if (dir) {
		verb = dir == 'p' ? _("Receiving") : dir == 'd' ? _("Deleting") : _("Sending");
		if (total && !circle)
			snprintf(pct, sizeof(pct), "  %u%%", (unsigned) ((u64) done * 100 / total));
		// How much of a new name fits beside the verb and "  100%".
		snprintf(identity, sizeof(identity), "%c%c%s", dir, circle ? 'c' : 'p', name);
		if (strcmp(identity, fitted)) {
			strcpy(fitted, identity);
			since = gettime();   // each new name starts still
			for (room = strlen(name); room > 1; --room) {
				snprintf(line, sizeof(line), "%s %.*s%s", verb, room, name, tail);
				if (line_fits(line, width))
					break;
			}
			// And how much of its end fits: where a bounce turns back.
			for (span = 0; span < (int) strlen(name) - 1; ++span) {
				if ((name[span] & 0xc0) == 0x80)
					continue;   // inside a UTF-8 character
				snprintf(line, sizeof(line), "%s %s%s", verb, name + span, tail);
				if (line_fits(line, width))
					break;
			}
		}
		if (room >= (int) strlen(name)) {
			snprintf(line, sizeof(line), "%s %s%s", verb, name, pct);
		} else {
			// The word stays at the left edge and the percentage (or circle)
			// at the right; the name moves between them. Letters differ in
			// width: a window further along the name may not fit where its
			// start did, so narrow it until it does beside "  100%".
			int r = room;

			split = true;
			do {
				name_window(part, sizeof(part), name, span, r,
							ticks_to_millisecs(diff_ticks(since, gettime())));
				snprintf(line, sizeof(line), "%s %s%s", verb, part, tail);
			} while (!line_fits(line, width) && --r > 1);
			snprintf(line, sizeof(line), "%s %s", verb, part);
		}
	} else {
		fitted[0] = 0;
	}
	snprintf(key, sizeof(key), "%d%d%s|%s", circle, split, line, pct);
	if (strcmp(key, shown)) {
		strcpy(shown, key);
		count = line[0] ? font_get_char_count(FONT_LABEL, line, width) : 0;
		if (count > 64)
			count = 64;
		if (count)
			font_plot_string(glyphs, count, FONT_LABEL, line, x, y, 0, width,
							 split ? FA_LEFT : FA_RIGHT, FA_EM_CENTERED);
		pct_count = split && pct[0] ? font_get_char_count(FONT_LABEL, pct, LINE_W) : 0;
		if (pct_count > 8)
			pct_count = 8;
		if (pct_count)
			font_plot_string(pct_glyphs, pct_count, FONT_LABEL, pct, x, y, 0, LINE_W,
							 FA_RIGHT, FA_EM_CENTERED);
	}
	if (count)
		gfx_frame_push(glyphs, count);
	if (pct_count)
		gfx_frame_push(pct_glyphs, pct_count);
	if (circle && dir) {
		// A quarter turn, spinning, while the size is unknown.
		unsigned filled = total ? transfer_arc_amount(done, total) : TRANSFER_ARC_TURN / 4;
		unsigned start = total ? 0 :
						 (unsigned) (ticks_to_millisecs(gettime()) / 8) % TRANSFER_ARC_TURN;

		// Only a new picture is drawn and flushed; the text and its scroll
		// timing are cached on their own.
		if ((int) filled != arc_filled || (int) start != arc_start) {
			transfer_arc_render(arc_pixels, filled, start);
			gfx_gen_tex(&arc, TRANSFER_ARC_SIZE, TRANSFER_ARC_SIZE, arc_pixels, GFXT_RGBA8);
			arc_filled = filled;
			arc_start = start;
		}
		gfx_qe_entity(&arc_entry, &arc, x + LINE_W - TRANSFER_ARC_SIZE,
					  y - TRANSFER_ARC_SIZE / 2, 0, theme_fonts[FONT_LABEL].color);
		gfx_frame_push(&arc_entry, 1);
	}
}

#define TURN_HOLD_MS 800
#define TURN_FADE_MS 1200

// HOME > Controller settings > Sideways remote: as a remote turns, the way
// it is read now shows at the top right for a moment, then fades.
static void remote_turn(void) {
	static gfx_queue_entry entry;
	static bool was[4], showing;
	static u64 since;
	u32 ms;
	int chan;

	for (chan = 0; chan < 4; ++chan) {
		bool now = hbc_agent_remote_sideways(chan);

		if (now != was[chan]) {
			gfx_entity *icon = theme_gfx[now ? THEME_REMOTE_SIDEWAYS : THEME_REMOTE_UPRIGHT];

			was[chan] = now;
			gfx_qe_entity(&entry, icon, view_width - 32 - icon->w, 32,
						  TEX_LAYER_CURSOR - 1, COL_DEFAULT);
			since = gettime();
			showing = true;
		}
	}
	if (!showing)
		return;
	ms = ticks_to_millisecs(diff_ticks(since, gettime()));
	if (ms >= TURN_HOLD_MS + TURN_FADE_MS) {
		showing = false;
		return;
	}
	if (ms > TURN_HOLD_MS)
		entry.entity.color = 0xffffff00 |
							 (255 - 255 * (ms - TURN_HOLD_MS) / TURN_FADE_MS);
	gfx_frame_push(&entry, 1);
}

// The pulse's frame, before this frame's focus changes can ask for the next,
// in the Menu's order: the first frame after the request starts the motor if
// its 7/120 s are not over yet; then A (bd) stops it, and once its time is
// over it stops; the gate opens once the period is over. With no pulse it
// keeps every motor off, as before.
static void rumble_frame (u32 bd) {
	u64 ms;
	bool on = false;

	if (rumble_period_ms) {
		ms = ticks_to_millisecs (diff_ticks (rumble_start, gettime ()));
		on = ms * 120 < RUMBLE_ON_120THS * 1000;
		if (rumble_pending && on)
			controls_rumble_start (&rumble_motors);
		rumble_pending = false;
		if (bd & PADS_A) {
			rumble_period_ms = RUMBLE_A_MS;
			on = false;
		}
		if (ms >= rumble_period_ms)
			rumble_period_ms = 0;
	}

	if (!on)
		controls_rumble (CONTROLS_RUMBLE_STOP);
}

void view_plot (view *v, u32 alpha, u32 *down, u32 *held, u32 *up) {
	u32 bd, bh, bu;
	bool wm;
	s32 x, y;
	f32 roll;
	s8 w, c;
	cursor_type ct;
	const gfx_queue_entry *av;
#ifdef ENABLE_SCREENSHOTS
	u16 ss_x, ss_y;
	u32 *ss_buf = NULL;
#endif

	bootscreen_tick ();
	controls_scan (&bd, &bh, &bu);
	rumble_frame (bd);
	wm = controls_ir (&x, &y, &roll);
	w = view_widget_at_xy (v, x - v->coords.x, y - v->coords.y);
	ct = CUR_STD;

	if (v->drag_btn) {
		if (bu & v->drag_btn)
			v->drag = false;

		if (bd & v->drag_btn)
			v->drag_moved = false;

		if ((w != -1) && (bd & v->drag_btn)) {
			v->drag = true;

			v->drag_widget = w;

			v->drag_start_x = x;
			v->drag_start_y = y;
		}

		if (v->drag && (bh & v->drag_btn)) {
			v->drag_x = x - v->drag_start_x;
			v->drag_y = y - v->drag_start_y;
			if (abs (v->drag_x) > 16 || abs (v->drag_y) > 16)
				v->drag_moved = true;

			ct = v->widgets[v->drag_widget].cur;
		}
	}

	c = v->cursor;

	if (v->cursor != -1) {
		widget_set_flag (&v->widgets[v->cursor], WF_CURSOR, false);
		v->cursor = -1;
	}

	wm = wm && cursor_enabled;

	if (wm) {
		view_set_focus (v, -1);

		if (w != -1) {
			if ((v->widgets[w].flags & CURSOR_FLAGS) == CURSOR_FLAGS) {
				widget_set_flag (&v->widgets[w], WF_CURSOR, true);
				v->cursor = w;

				if ((c != w) && (ct != CUR_DRAG) && (v->widgets[w].flags & WF_RUMBLE))
					view_rumble(true, VIEW_RUMBLE_BUTTON_MS);
			}

			if ((v->widgets[w].flags & FOCUS_FLAGS) == FOCUS_FLAGS)
				view_set_focus (v, w);
		}
	}

	// The avatar poses its Mii now; it draws in place, over the background
	// and bubbles, when the frame reaches its entry (avatar.c).
#ifdef HBC_HANG_DIAG
	hbc_agent_alive ();
#endif
	av = avatar_shown ? avatar_frame (wm, x, y, bd, bh) : NULL;

	gfx_frame_start ();

	gfx_frame_push (&entry_bg, 1);

	if (under_entry)
		gfx_frame_push (under_entry, 1);

	if (view_bubbles)
		bubble_update(wm, x, y);

	if (av)
		gfx_frame_push (av, 1);

	if (logo_shown)
		gfx_frame_push (&entry_logo, 1);

	view_push_view (v, alpha);

	if (throbber_enabled)
		gfx_frame_push(&entry_throbber, 1);

	transfer_line();
	remote_turn();

	if (wm) {
		if ((w != -1) && (ct != CUR_DRAG))
			ct = v->widgets[w].cur;

		cursors_queue (cur, ct, x, y, roll);

		gfx_frame_push (cur, 2);
	}

#ifdef ENABLE_SCREENSHOTS
	// ZR + ZL on Classic Controller
	if ((bh & PADS_NET_INIT) && (bd & PADS_SCREENSHOT)) {
		gfx_get_efb_size(&ss_x, &ss_y);
		ss_buf = (u32 *) pmalloc(ss_x * ss_y * sizeof(u32));

		gfx_set_efb_buffer(ss_buf);
	}
#endif

	gfx_frame_end ();

#ifdef ENABLE_SCREENSHOTS
	if (ss_buf) {
		save_rgba_png(ss_buf, ss_x, ss_y);
		free(ss_buf);
	}
#endif

	if (down)
		*down = bd;

	if (held)
		*held = bh;

	if (up)
		*up = bu;
}

// The pulse the focus coming to a button gives: picks its motors now
// (controls_rumble_pick: the remote that moved the focus, or the GameCube
// controller with HOME's GameCube rumble on); view_plot's rumble_frame starts
// them the next frame and ends the pulse. Not while the last one runs or
// rests, nor when the console's rumble setting is off. True when there was a
// motor to pick; with none nothing is counted and no rest follows.
bool view_rumble (bool by_pointer, u32 period_ms) {
	if (!rumble_enabled || rumble_period_ms)
		return false;

	if (!controls_rumble_pick(by_pointer ? CONTROLS_RUMBLE_POINTER : CONTROLS_RUMBLE_DPAD,
							  &rumble_motors))
		return false;
	rumble_start = gettime ();
	rumble_period_ms = period_ms;
	rumble_pending = true;
	return true;
}

bool view_rumble_enabled (void) {
	return rumble_enabled;
}

// B backs out of a dialog when it is let go without dragging: B also drags
// the text it is held on, so a press that moved the pointer was a scroll.
bool view_back (const view *v, u32 up) {
	return (up & PADS_B) && !v->drag_moved;
}

void view_fade (view *v, s16 z, u32 c1, u32 c2, u32 c3, u32 c4, u8 steps,
				s8 modifier) {
	view *vf;
	u8 i;

	vf = view_new (1, v, 0, 0, 0, 0);

	widget_gradient (&vf->widgets[0], -32, -32, z, view_width + 64,
						view_height + 64, c1, c2, c3, c4);

	for (i = 0; i < steps; ++i) {
		widget_fade_gradient (&vf->widgets[0], modifier);

		view_plot (vf, 0, NULL, NULL, NULL);
	}
}

void view_set_focus (view *v, s8 new_focus) {
	if (v->focus != -1)
		v->widgets[v->focus].flags &= ~((u32) WF_FOCUSED);

	v->focus = new_focus;

	if (v->focus != -1)
		v->widgets[v->focus].flags |= WF_FOCUSED;
}

void view_dpad_focused (const view *v, s8 was) {
	if (v->focus >= 0 && v->focus != was && (v->widgets[v->focus].flags & WF_RUMBLE))
		view_rumble(false, VIEW_RUMBLE_BUTTON_MS);
}

u8 view_set_focus_prev (view *v) {
	s16 i;
	s8 was = v->focus;

	if (v->focus < 1)
		return v->focus;

	for (i = v->focus - 1; i >= 0; --i)
		if ((v->widgets[i].flags & FOCUS_FLAGS) == FOCUS_FLAGS) {
			view_set_focus (v, i);

			break;
		}

	view_dpad_focused (v, was);
	return v->focus;
}

u8 view_set_focus_next (view *v) {
	u8 i;
	s8 was = v->focus;

	if (v->focus == v->widget_count - 1)
		return v->focus;

	for (i = v->focus + 1; i < v->widget_count; ++i)
		if ((v->widgets[i].flags & FOCUS_FLAGS) == FOCUS_FLAGS) {
			view_set_focus (v, i);

			break;
		}

	view_dpad_focused (v, was);
	return v->focus;
}

u8 view_move_focus(view *v, s8 mod) {
	s8 was = v->focus;

	if (v->focus + mod < 1)
		return v->focus;

	if (v->focus + mod > v->widget_count - 1)
		return v->focus;

	if ((v->widgets[v->focus + mod].flags & FOCUS_FLAGS) == FOCUS_FLAGS)
		view_set_focus (v, v->focus + mod);

	view_dpad_focused (v, was);
	return v->focus;
}

void view_enable_cursor (bool enable) {
	cursor_enabled = enable;
}

s8 view_widget_at_xy (const view *v, s32 x, s32 y) {
	s16 i;
	widget *w;
	s16 wx, wy;

	for (i = v->widget_count - 1; i >= 0; --i) {
		w = &v->widgets[i];

		if (w->type == WT_MEMO) {
			wx = w->coords.x;
			wy = w->memo.y_max;
		} else {
			wx = w->coords.x;
			wy = w->coords.y;
		}

		if (w->width && w->height && (x >= wx) && (y >= wy) &&
				(x <= wx + w->width) && (y <= wy + w->height))
			return i;
	}

	return -1;
}

s8 view_widget_at_ir (const view *v) {
	s32 x, y;

	if (!cursor_enabled || !controls_ir (&x, &y, NULL))
		return -1;

	return view_widget_at_xy (v, x - v->coords.x, y - v->coords.y);
}

void view_show_logo(bool show) {
	logo_shown = show;
}

void view_show_avatar(bool show) {
	avatar_shown = show;
}

void view_set_under(const gfx_queue_entry *e) {
	under_entry = e;
}

void view_show_throbber(bool show) {
	entry_throbber.entity.rad = 0;
	throbber_enabled = show;
}

void view_throbber_tickle(void) {
	entry_throbber.entity.rad -= 0.1f;
}

