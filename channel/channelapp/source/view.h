#ifndef _VIEW_H_
#define _VIEW_H_

#include <gctypes.h>

#include "widgets.h"

typedef struct _view {
	gfx_coordinates coords;
	gfx_queue_entry qe_coords_push, qe_coords_pop;

	u8 widget_count;
	widget *widgets;

	const struct _view *sub_view;

	s8 focus;
	s8 cursor;

	bool drag;
	bool drag_moved;
	s8 drag_widget;
	u32 drag_btn;
	s32 drag_start_x, drag_start_y, drag_x, drag_y;
} view;

extern bool view_bubbles;
extern bool allow_screenshot;

void view_init ();
void view_deinit ();
void view_theme_reinit(void);

view * view_new (u8 widget_count, const view *sub_view, s16 x, s16 y, s16 z,
				 u32 drag_btn);
void view_free (view *v);

void view_plot (view *v, u32 alpha, u32 *down, u32 *held, u32 *up);
bool view_back (const view *v, u32 up);
// One short pulse when the focus comes to a button (the next view_plot calls
// start and end it), on the controller that moved it: the pointing remote
// (by_pointer), else the one whose D-pad did (controls_rumble_pick). The Wii
// Menu's pulse: the motor on from the next frame until 7/120 s from this
// call, and no next pulse until period_ms from it, the Menu's own for its
// buttons or for its keyboard's keys. True when it has a motor to start;
// false while the last one runs or rests, when the console's rumble setting
// is off, or when no controller has a motor to start.
#define VIEW_RUMBLE_BUTTON_MS 200
#define VIEW_RUMBLE_KEYBOARD_MS 300
bool view_rumble (bool by_pointer, u32 period_ms);
// The console's rumble setting (SYSCONF's motor mode) as read at the start.
bool view_rumble_enabled (void);
void view_fade (view *v, s16 z, u32 c1, u32 c2, u32 c3, u32 c4, u8 steps,
				s8 modifier);

void view_set_focus (view *v, s8 new_focus);
// The D-pad moves the focus (the pulse is the D-pad's, view_dpad_focused).
u8 view_set_focus_prev (view *v);
u8 view_set_focus_next (view *v);
u8 view_move_focus(view *v, s8 mod);
// The D-pad moved v's focus from was (-1: from another page): the pulse on
// the controller whose D-pad did it, when the focus came to another button
// that rumbles, as the pointer coming to it gives (view_rumble).
void view_dpad_focused (const view *v, s8 was);

void view_enable_cursor (bool enable);
s8 view_widget_at_xy (const view *v, s32 x, s32 y);
s8 view_widget_at_ir (const view *v);

void view_show_throbber(bool show);
// The HBC logo along the bottom; the Mii playground hides it (its buttons
// are there).
void view_show_logo(bool show);
// The avatar's Mii beside the app list; hidden, it is not posed or drawn
// (a screen of its own over it: the keyboard test).
void view_show_avatar(bool show);
// A screen drawn over HBC's background and under everything else (the
// keyboard test's Wii Menu look, which draws itself): this entry is pushed
// each frame right after the background, until it is NULL again. The entry
// must stay valid while it is set.
void view_set_under(const gfx_queue_entry *e);
// How this start shows a file name too wide for the transfer line:
// "scroll", "bounce" or "truncate" (picked at random), or "none" yet.
const char *view_transfer_style(void);
// For tests: use that style ("scroll", "bounce", "truncate") instead of the
// random pick, until HBC restarts; false for an unknown name. HBCT,
// `hbc.py transfer-style NAME`.
bool view_force_transfer_style(const char *style);
void view_throbber_tickle(void);

#endif

