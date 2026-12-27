// HBC's HOME button, built on the in-app agent's overlay (sdk/hbc_agent/hbc_agent.h).
//
// This file doubles as the worked example for apps that want the overlay:
// everything HBC does to use it is here, and each step says why. In short:
//
//   1. hbc_agent_init() once at start-up, with a config that says what this
//      app is and how it wants the overlay to behave.
//   2. Optionally, a menu of its own on one of the bar's app slots.
//   3. hbc_agent_home() (here hbc_agent_home_fb()) when HOME is pressed.
//   4. Act on whatever the user chose once the overlay has closed.
//
// The old HOME menu's buttons and information (Back, About, Launch BootMii,
// Exit to System Menu, Priiloader menu, Shutdown, the Wii's IP, HBC's and IOS's versions)
// live in the "HBC" slot's menu; B takes the place of Back.

#include <stdio.h>
#include <string.h>
#include <malloc.h>

#include <ogcsys.h>
#include <network.h>

#include "../config.h"
#include "../build_tag.h"
#include "bootscreen.h"
#include "../../../sdk/hbc_agent/hbc_agent.h"
#include "controls.h"
#include "gfx.h"
#include "keyboard.h"
#include "loader.h"
#include "miires.h"
#include "avatar.h"
#include "panic.h"
#include "title.h"
#include "xml.h"

#include "home.h"

// ---- The "HBC" slot's menu -------------------------------------------------
//
// An app slot can be one button (hbc_agent_set_slot) or a menu of its own
// (hbc_agent_set_slot_menu). The overlay reads this array, and the strings
// its info rows point at, every frame while it is open, so both live for
// the whole session and the strings are updated in place before each
// opening (home_show).

static char version_text[32];
static char ios_text[32];
static char network_text[40];

// What the user picked, for main() to carry out once the overlay is closed.
static volatile home_action picked;

static void pick(void *user) {
	picked = (home_action) (u32) user;
}

// Save Wii Menu art: a button without HBC_AGENT_ITEM_CLOSE runs while the
// overlay is still up, so its toast can say how the copy went (a second or
// two; the overlay waits). See miires.c.
static void save_mii_faces(void *user) {
	char msg[64];

	(void) user;
	hbc_agent_toast("Saving Wii Menu art...");
	if (miires_save(msg, sizeof(msg)) >= 0)
		avatar_reload();   // the avatar can stand now
	hbc_agent_toast(msg);
}

// Info rows first, then buttons, which the overlay pairs two to a row.
// HBC_AGENT_ITEM_CLOSE closes the overlay before calling pick(): every one
// of these hands control to HBC's own screens or shutdown path, which must
// not run while the overlay still owns the screen.
static hbc_agent_item hbc_items[] = {
	{ "Version", version_text, NULL, NULL, 0 },
	{ "IOS", ios_text, NULL, NULL, 0 },
	{ "Network", network_text, NULL, NULL, 0 },
	{ "About", NULL, pick, (void *) HOME_ABOUT, HBC_AGENT_ITEM_CLOSE },
	{ "Launch BootMii", NULL, pick, (void *) HOME_BOOTMII, HBC_AGENT_ITEM_CLOSE },
	{ "Exit to System Menu", NULL, pick, (void *) HOME_SYSTEM_MENU, HBC_AGENT_ITEM_CLOSE },
	// Priiloader's menu. Offered always: a reliable "is Priiloader installed"
	// check needs NAND rights HBC does not have, and on a Wii without it this
	// goes to the System Menu.
	{ "Priiloader menu", NULL, pick, (void *) HOME_PRIILOADER, HBC_AGENT_ITEM_CLOSE },
	{ "Shutdown", NULL, pick, (void *) HOME_SHUTDOWN, HBC_AGENT_ITEM_CLOSE },
	{ "Restart network", NULL, pick, (void *) HOME_NETWORK, HBC_AGENT_ITEM_CLOSE },
	{ "Save Wii Menu art", NULL, save_mii_faces, NULL, 0 },
	{ "Mii playground", NULL, pick, (void *) HOME_PLAYGROUND, HBC_AGENT_ITEM_CLOSE },
	{ "Keyboard playground", NULL, pick, (void *) HOME_KBDPLAY, HBC_AGENT_ITEM_CLOSE },
};
#define BOOTMII_ITEM 4

// ---- Exit and DEV hooks --------------------------------------------------

// Exit's choices would otherwise leave straight from inside the overlay.
// HBC has a shutdown path of its own that saves settings and stops its
// threads first, so it takes the choice and returns true ("handled").
static bool exit_choice(int choice, void *user) {
	(void) user;

	switch (choice) {
	case HBC_AGENT_EXIT_SYSTEM_MENU:
		picked = HOME_SYSTEM_MENU;
		return true;
	case HBC_AGENT_EXIT_RESTART:
		picked = HOME_RESTART;
		return true;
	case HBC_AGENT_EXIT_POWER_OFF:
		picked = HOME_SHUTDOWN;
		return true;
	}
	return false;
}

// DEV > Save: HBC's settings are its only state worth saving by hand. It
// says why when there is nothing to do: a DOL sent over Wiiload runs without
// the installed channel's NAND identity, so it has no data folder to save
// to, and settings_save() also returns false when nothing has changed.
static bool save(void *user) {
	(void) user;
	if (!title_get_path()[0]) {
		hbc_agent_toast("Wiiload HBC: save needs the installed channel");
		return false;
	}
	settings.sideways_remotes = hbc_agent_sideways_remotes();
	settings.gc_rumble = hbc_agent_gc_rumble();
	if (!settings_changed()) {
		hbc_agent_toast("Settings are already saved");
		return true;
	}
	return settings_save();
}

// Each overlay frame: keep the network thread going, and read the USB
// keyboard, which the overlay does not know, into its key queue. Without
// this a keyboard opened HOME but could not move in it, and the keys
// pressed there waited in keyboard.c until HBC's loop came back: an Enter
// then launched the selected app (1.14 audit).
static void on_frame(void *user) {
	static const struct { u32 button; char key; } keys[] = {
		{ WPAD_BUTTON_UP, 'u' }, { WPAD_BUTTON_DOWN, 'd' },
		{ WPAD_BUTTON_LEFT, 'l' }, { WPAD_BUTTON_RIGHT, 'r' },
		{ WPAD_BUTTON_A, 'a' }, { WPAD_BUTTON_B, 'b' },
		{ WPAD_BUTTON_HOME, 'h' }, { WPAD_BUTTON_1, '1' }, { WPAD_BUTTON_2, '2' },
	};
	char pressed[sizeof(keys) / sizeof(keys[0]) + 1];
	u32 down, i, n = 0;

	(void) user;
	bootscreen_tick();
	loader_signal_threads();

	keyboard_scan();
	down = keyboard_down();
	for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
		if (down & keys[i].button)
			pressed[n++] = keys[i].key;
	pressed[n] = 0;
	if (n)
		hbc_agent_push_keys(pressed);
	if (main_exit_asked())   // RESET or Power: HOME closes the overlay
		hbc_agent_push_keys("h");
}

// ---- BootMii --------------------------------------------------------------

// BootMii installed as IOS254 has a TMD whose title starts "BM"; offering
// it otherwise would reboot into nothing.
static bool bootmii_is_installed(u64 title_id) {
	u32 tmd_view_size;
	u8 *tmdbuf;
	bool ret;

	if (ES_GetTMDViewSize(title_id, &tmd_view_size) < 0)
		return false;
	if (tmd_view_size < 90 || tmd_view_size > 1024)
		return false;

	tmdbuf = pmemalign(32, 1024);
	if (ES_GetTMDView(title_id, (tmd_view *) tmdbuf, tmd_view_size) < 0) {
		free(tmdbuf);
		return false;
	}
	ret = tmdbuf[50] == 'B' && tmdbuf[51] == 'M';
	free(tmdbuf);
	return ret;
}

// ---- Setup --------------------------------------------------------------

void home_init(void) {
	// The config is copied, so a local is fine. Every field left 0 keeps
	// the agent's default.
	hbc_agent_config cfg = { 0 };

	cfg.name = "The Homebrew Channel";
	cfg.version = CHANNEL_BUILD_STR;

	// HBC answers port 4299 itself (loader.c, devnet.c), so the agent must
	// not start a second server or bring up the network on its own. It
	// still serves `hbc.py key` and `screen`: devnet.c passes HBCK and HBCP
	// requests to hbc_agent_handle().
	cfg.no_network = true;
	// HBC is the loader apps return to; a crash here has nowhere to report
	// to, so keep libogc's own crash screen.
	cfg.no_crash_handler = true;
	// HBC handles Reset and Power, starts apps itself, and has no main()
	// stack worth a breakpoint: the agent's safety tools stay out.
	cfg.no_safety = HBC_AGENT_NO_STACK_GUARD | HBC_AGENT_NO_BUTTONS | HBC_AGENT_NO_FLUSH |
					HBC_AGENT_NO_FRAMES | HBC_AGENT_NO_THREADS;
	// HBC reads GameCube controllers too (controls.c calls PAD_Init), and
	// Z+START on one opens this menu, so the overlay must read them as well.
	cfg.gc_pads = true;
	// Controller settings > Sideways remote turns the app list's D-pad too
	// (controls.c); HBC keeps it in settings.xml (main.c, save()).
	cfg.sideways_remotes = settings.sideways_remotes;
	// Controller settings > GameCube rumble: HBC's pulse also rumbles a
	// GameCube controller whose D-pad moved the focus (controls_rumble); off
	// by default, kept in settings.xml like Sideways remote.
	cfg.gc_rumble_setting = true;
	cfg.gc_rumble = settings.gc_rumble;
	// "Exit to The Homebrew Channel" from inside HBC would only restart it.
	cfg.hide_exit_choices = 1 << HBC_AGENT_EXIT_HBC;
	cfg.on_exit_choice = exit_choice;
	cfg.on_save = save;
	// The overlay runs its own frame loop, so HBC's main loop stops while
	// it is open; its network thread, though, accepts a connection only
	// when told to each frame. Keep telling it, so hbc.py and file
	// transfers still work with the HOME menu up, and pass the USB
	// keyboard on.
	cfg.on_frame = on_frame;
#ifdef HBC_HANG_DIAG
	// A diagnostic build: HBC's main loop stuck 6 s is reported as a hang,
	// with its backtrace, and the agent takes the way out (view.c calls
	// hbc_agent_alive() each frame).
	cfg.hang_s = 6;
#endif
	hbc_agent_init(&cfg);

	if (!bootmii_is_installed(TITLEID_BOOTMII))
		hbc_items[BOOTMII_ITEM].flags |= HBC_AGENT_ITEM_DISABLED;

	// Slot 0 is the button left of Exit. The right one (slot 1) keeps the
	// agent's default, Shot, which saves the frame to sd:/screenshots.
	hbc_agent_set_slot_menu(0, "HBC", "The Homebrew Channel", hbc_items,
							sizeof(hbc_items) / sizeof(hbc_items[0]));
}

bool home_requested(u32 buttons_down, u32 buttons_held) {
	// hbc_agent_home_pending() is true once after `hbc.py key h`, so the
	// menu can be opened (and tested) from the PC.
	return (buttons_down & PADS_HOME) ||
		   ((buttons_down & PADS_GC_HOME) &&
			((buttons_down | buttons_held) & PADS_GC_HOME) == PADS_GC_HOME) ||
		   hbc_agent_home_pending();
}

// ---- Showing it -------------------------------------------------------------

// Low MEM1, where HBC loads the apps it launches, is unused while the menu
// runs: an app is copied there only after HBC's main loop has ended. HBC's
// heap is in MEM2 by the time the menu is up, and the video interface only
// scans out MEM1, so the overlay borrows two framebuffers from here rather
// than allocating them.
#define HOME_FB_ADDR 0x80a00000

home_action home_show(void) {
	GXRModeObj *vmode = gfx_video_mode();
	u32 size = VIDEO_GetFrameBufferSize(vmode);
	u8 *fb0 = (u8 *) HOME_FB_ADDR;
	u8 *fb1 = fb0 + ((size + 31) & ~31);
	// Not while the network starts: net_gethostip() then sleeps half a second.
	u32 ip = loader_tcp_initialized() ? net_gethostip() : 0;

	// Refresh the info rows; the overlay copies them each frame.
	snprintf(version_text, sizeof(version_text), "%s", CHANNEL_BUILD_STR);
	snprintf(ios_text, sizeof(ios_text), "IOS%d v%d.%d", IOS_GetVersion(),
			 IOS_GetRevisionMajor(), IOS_GetRevisionMinor());
	if (ip)
		snprintf(network_text, sizeof(network_text), "%u.%u.%u.%u", ip >> 24,
				 (ip >> 16) & 0xff, (ip >> 8) & 0xff, ip & 0xff);
	else
		snprintf(network_text, sizeof(network_text), "Not initialized");

	// HBC buzzes a controller when the focus comes to a button and stops it a
	// few frames later from its own loop, which the overlay pauses: stop it
	// now, or it would buzz until the overlay closed.
	controls_rumble(CONTROLS_RUMBLE_STOP);

	// Runs its own frame loop until the user closes it (B at the top, or
	// HOME), calling pick() or exit_choice() on the way out.
	picked = HOME_NONE;
	hbc_agent_home_fb(vmode, fb0, fb1);
	// A key that closed the overlay is still down: let HBC's loop see it
	// as held, not as a new press.
	keyboard_scan();
	return picked;
}
