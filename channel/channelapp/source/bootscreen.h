#ifndef _BOOTSCREEN_H_
#define _BOOTSCREEN_H_

// The start-up call log (bootlog.h) on the TV, for a start that hangs: when
// the menu is not up 5 s after the start, the calls are drawn on the
// framebuffer and redrawn twice a second, calls with no answer on dark red.
// A black screen then shows what HBC waits on (and the bench capture records
// it). Once the menu is up the same list comes back, under "main loop stopped
// N s", when the menu draws no frame for 20 s. The thread asks IOS and GX for
// nothing: it writes the framebuffer with the CPU.

// Starts the thread that draws the list. After gfx_init_video, so there is a
// framebuffer to draw on.
void bootscreen_start(void);

// The menu is about to draw its first frame: the start-up list ends, and from
// now on the thread watches bootscreen_tick().
void bootscreen_menu_up(void);

// The main thread draws a frame (view_plot, and the HOME overlay's on_frame).
void bootscreen_tick(void);
// How long ago that was, 0 before the menu is up. From an interrupt, too.
u32 bootscreen_still_ms(void);

// HBC leaves its menu: nothing is drawn any more, and a draw in progress ends
// first.
void bootscreen_stop(void);

#endif
