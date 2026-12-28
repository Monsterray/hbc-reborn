#include <sys/types.h>
#include <sys/stat.h>
#include <malloc.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <unistd.h>
#include <locale.h>
#include <ctype.h>
#include <time.h>

#include <ogcsys.h>
#include <ogc/machine/processor.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/conf.h>
#include <debug.h>

#include "../config.h"
#include "../build_tag.h"
#include "bss_pad.h" // build/, from the Makefile's BSS_PAD
#include "controls.h"
#include "keyboard.h"
#include "appentry.h"
#include "playtime.h"
#include "gfx.h"
#include "tex.h"
#include "theme.h"
#include "cursors.h"
#include "font.h"
#include "widgets.h"
#include "avatar.h"
#include "miipick.h"
#include "miiplay.h"
#include "kbdtest.h"
#include "kbdplay.h"
#include "view.h"
#include "bubbles.h"
#include "dialogs.h"
#include "browser.h"
#include "home.h"
#include "netrecovery.h"
#include "netreload.h"
#include "leave.h"
#include "isfs.h"
#include "loader.h"
#include "devnet.h"
#include "bootlog.h"
#include "bootscreen.h"
#include "usbstart.h"
#include "usbguard.h"
#include "zmem.h"
#ifdef ENABLE_UPDATES
#include "http.h"
#include "update.h"
#endif
#include "i18n.h"
#include "dvd.h"
#include "panic.h"
#include "manage.h"
#include "../../../sdk/hbc_agent/hbc_agent.h"
#include "../../../sdk/hbc_agent/sysmenu.h"
#include "xml.h"
#include "title.h"

#if BSS_PAD
static u8 bss_pad[BSS_PAD];
#endif

// Languages
#include "spanish_mo.h"
#include "dutch_mo.h"
#include "german_mo.h"
#include "french_mo.h"
#include "italian_mo.h"
#include "japanese_mo.h"

#ifdef DEBUG_APP
//#define GDBSTUB
#else
#undef GDBSTUB
#endif

#define WARN_SPLIT 360

// How long IOS's USB module gets to answer at the start, and the IOS HBC
// goes on with when it does not (see main_pre).
#define USB_CHECK_MS 1500
#define USB_STUCK_IOS 80
// How long the stuck request gets to answer after its ports are unplugged.
#define USB_UNPLUG_MS 1000

extern const u8 stub_bin[];
extern const u8 stub_bin_end;
extern const u32 stub_bin_size;

u64 *conf_magic = STUB_ADDR_MAGIC;
u64 *conf_title_id = STUB_ADDR_TITLE;

// Set from the Reset and Power callbacks (interrupt context) too.
static volatile bool should_exit;
static s64 hbc_start;

static void mark(const char *name) {
	devnet_boot_mark(name);
}
static volatile bool shutdown;
static bool restart;
// HOME > HBC > "Priiloader menu": leave for Priiloader's menu, not the System Menu.
static bool priiloader_menu;
#ifdef GDBSTUB
static volatile bool gdb;
#endif
static const char *text_delete;
static const char *text_error_delete;

s32 __IOS_LoadStartupIOS(void) {
#if 0
	__ES_Init();
	__IOS_LaunchNewIOS(58);
#endif
	return 0;
}

#define MEM2_PROT          0x0D8B420A
#define ES_MODULE_START (u16*)0x939F0000

static const u16 ticket_check[] = {
    0x685B,               // ldr r3,[r3,#4] ; get TMD pointer
    0x22EC, 0x0052,       // movls r2, 0x1D8
    0x189B,               // adds r3, r3, r2; add offset of access rights field in TMD
    0x681B,               // ldr r3, [r3]   ; load access rights (haxxme!)
    0x4698,               // mov r8, r3  ; store it for the DVD video bitcheck later
    0x07DB                // lsls r3, r3, #31; check AHBPROT bit
};

static int patch_ahbprot_reset(void)
{
	u16 *patchme;

	if ((read32(0x0D800064) == 0xFFFFFFFF) ? 1 : 0) {
		write16(MEM2_PROT, 2);
		for (patchme=ES_MODULE_START; patchme < ES_MODULE_START+0x4000; ++patchme) {
			if (!memcmp(patchme, ticket_check, sizeof(ticket_check)))
			{
				// write16/uncached poke doesn't work for MEM2
				patchme[4] = 0x23FF; // li r3, 0xFF
				DCFlushRange(patchme+4, 2);
				return 0;
			}
		}
		return -1;
	} else {
		return -2;
	}
}

static void reset_cb(u32 irq, void *ctx) {
#ifdef GDBSTUB
	gdb = true;
#else
	should_exit = true;
	leave_pressed();
#endif
}

static void power_cb(void) {
	should_exit = true;
	shutdown = true;
	leave_pressed();
}

bool main_exit_asked(void) {
	return should_exit;
}

void config_language(void) {
	s32 language;
	const void *mo;

	// this is probably wrong, but we don't let the C library do any UTF-8 text
	// processing worth mentioning anyway, and I'm scared of what might happen
	// if I change this :P
	setlocale(LC_CTYPE, "C-ISO-8859-1");

#ifdef FORCE_LANG
	language = FORCE_LANG;
#else
	language = CONF_GetLanguage();
	if (language < 0)
		language = CONF_LANG_ENGLISH;
#endif

	mo = NULL;

	switch (language) {
		case CONF_LANG_ENGLISH:
			mo = NULL;
			break;

		case CONF_LANG_SPANISH:
			mo = spanish_mo;
			break;

		case CONF_LANG_FRENCH:
			mo = french_mo;
			break;

		case CONF_LANG_GERMAN:
			mo = german_mo;
			break;

		case CONF_LANG_DUTCH:
			mo = dutch_mo;
			break;

		case CONF_LANG_ITALIAN:
			mo = italian_mo;
			break;

		case CONF_LANG_JAPANESE:
			if (theme.langs & TLANG_JA) {
				mo = japanese_mo;
			} else {
				gprintf("language ja disabled due to missing theme support\n");
				language = CONF_LANG_ENGLISH;
			}
			break;

		default:
			gprintf("unsupported language %d, defaulting to English\n",
					language);
			language = CONF_LANG_ENGLISH;
	}

	gprintf("configuring language: %d with mo file at %p\n", language, mo);
	i18n_set_mo(mo);
}


static void network_config_read(void);

static void main_pre(void) {
#ifdef DEBUG_APP
	if(usb_isgeckoalive(USBGECKO_CHANNEL))
		CON_EnableGecko(USBGECKO_CHANNEL, 1);

#ifdef GDBSTUB
	DEBUG_Init(GDBSTUB_DEVICE_USB, USBGECKO_CHANNEL);
#endif
#endif

	AUDIO_Init(NULL);
	DSP_Init();
	AUDIO_StopDMA();
	AUDIO_RegisterDMACallback(NULL);
	mark("audio");

	gfx_init_video();
	PAD_Init();
	mark("video");
	// Before any other IOS call that could be stuck: the probes of the modules
	// start-up asks, and the TV list, which needs the framebuffer.
	bootlog_start();
	bootscreen_start();

	// A USB drive a reset left mid-transfer can wedge IOS58's USB module
	// (USB 2.0, EHCI) until it is unplugged, and then the remotes, ES and
	// NAND all wait behind it: a black screen (usbstart.h). HBC first
	// disables the drive's EHCI ports in software, which fails the stuck
	// request as a pull does. Without AHBPROT, with no port to disable, or if
	// the request still does not answer, it reloads IOS80 (the Wii Menu's),
	// which has no EHCI driver and leaves the drive alone. Either way HBC
	// carries on without USB drives and keyboards. The reload keeps HBC's
	// hardware access (AHBPROT) because ES is patched first.
	if (!usbstart_check(USB_CHECK_MS)) {
		mark("usb_stuck");
		hlog("Start-up: USB did not answer in %u ms: unplugging its ports, no USB drives\n",
			 USB_CHECK_MS);
		if (usbstart_unplug(USB_UNPLUG_MS)) {
			mark("usb_unplugged");
		} else {
			// A reload waits behind the stuck request too, but ends once the
			// drive is pulled.
			hlog("Start-up: USB still stuck: IOS%d\n", USB_STUCK_IOS);
			BOOTLOG("patch_ahbprot_reset", patch_ahbprot_reset());
			// On usbguard's worker, so the stuck reload is seen as such.
			if (BOOTLOG("IOS_ReloadIOS", usbguard_reload_ios(USB_STUCK_IOS, NULL)) >= 0)
				usbstart_ios_reloaded();
			else
				hlog("Start-up: IOS%d did not load: no Wii Remotes\n", USB_STUCK_IOS);
			mark("usb_stuck_ios");
		}
	}

	leave_init();
	SYS_SetResetCallback(reset_cb);
	BOOTLOG_VOID("title_init (ES)", title_init());
	SYS_SetPowerCallback(power_cb);
	mark("title");

	gprintf("installing stub (%u)\n", stub_bin_size);

#ifdef DEBUG_APP
	if (stub_bin_size > 0x1800)
		gprintf("WARNING: stub too big!\n");
#endif

	if (title_get_id() != MY_TITLEID &&
			memcmp((void *) 0x80001804, "STUBHAXX", 8) == 0) {
		gprintf("keeping the launching channel's return stub\n");
	} else {
		memcpy((u32 *) 0x80001800, stub_bin, stub_bin_size);
		DCFlushRange((u32 *) 0x80001800, stub_bin_size);
		*conf_title_id = title_get_id();
		*conf_magic = *conf_title_id ? STUB_MAGIC : 0;
		DCFlushRange(conf_magic, 16);
	}

	gprintf ("startup\n");
	gprintf("IOS Version: IOS%d %d.%d\n",
			IOS_GetVersion(), IOS_GetRevisionMajor(), IOS_GetRevisionMinor());

	BOOTLOG("ISFS_Initialize", ISFS_Initialize());
	BOOTLOG_VOID("network settings (NAND)", network_config_read());
	mark("isfs");

	WiiDVD_StopMotorAsync();

	gfx_init();
	mark("gfx");
	app_entry_init();
	mark("apps_thread");
	theme_xml_init();
	BOOTLOG_VOID("theme_init", theme_init(NULL, 0));
	mark("theme");
	config_language();
	BOOTLOG_VOID("loader_init", loader_init());
	mark("language_loader");
#ifdef HBC_TEST_BOOT_STALL
	// Test builds only: a start-up call that takes 12 s, for the TV list.
	BOOTLOG_VOID("test stall", usleep(12 * 1000 * 1000));
#endif
	controls_init();
	cursors_init();
	mark("controls_cursors");
	font_init();
	mark("font");
	widgets_init();
	view_init();
	dialogs_init();
	mark("widgets_views");
}

// A Wiiload upload's name for the play log, until an agent app names itself
// (playtime.c): the file it was sent as, when its first argument is that
// (hbc.py and wiiload send it), without folder or extension. Other loaders'
// first argument can be anything (a ROM, an option): then "Wiiload".
static void wiiload_name(char *out, size_t size, const loader_result *ld) {
	const char *arg = ld->args_len ? ld->args : "", *p;
	char *dot;

	for (p = arg; *p; ++p)
		if (*p == '/' || *p == '\\' || *p == ':')
			arg = p + 1;
	strlcpy(out, arg, size);
	dot = strrchr(out, '.');
	if (dot && dot != out && (!strcasecmp(dot, ".dol") || !strcasecmp(dot, ".elf")))
		*dot = 0;
	else
		strlcpy(out, "Wiiload", size);
}

static void load_text(void)
{
	text_delete = _("Do you really want to delete this application?");
	text_error_delete = _("Error deleting '%s'");
}

// The last network reload's note (netreload.h), read before anything can write
// over it.
static netreload_note reload_note;
_Static_assert(NETRELOAD_ADDR >= HBC_CRASH_ADDR + sizeof(hbc_crash_block) &&
			   NETRELOAD_ADDR + sizeof(netreload_note) <= HBC_LASTLOG_ADDR,
			   "the note overlaps the crash block or the kept log");

static void reload_note_read(void) {
	DCInvalidateRange((void *) NETRELOAD_ADDR, sizeof(reload_note));
	reload_note = *(netreload_note *) NETRELOAD_ADDR;
}

static void reload_note_write(void) {
	*(netreload_note *) NETRELOAD_ADDR = reload_note;
	DCFlushRange((void *) NETRELOAD_ADDR, sizeof(reload_note));
}

// Said at once, busy menu or not: an app launched seconds after the reload would
// otherwise leave a note that forbids every later one.
static void reload_note_came_up(void) {
	if (netreload_came_up(&reload_note, loader_net_starts())) {
		reload_note_write();
		hlog("Network: up again since HBC started itself again\n");
	}
}

static u32 menu_ms(void) {
	return ticks_to_millisecs(gettime());
}

// Whether the Wii has no connection set up, so no restart would help. Read at
// start-up, before the network's: with IOS hung the NAND does not answer
// either, and the menu froze on this read, about to restart HBC.
static bool no_connection;

static void network_config_read(void) {
	u8 *cfg = NULL;
	s32 len = isfs_get("/shared2/sys/net/02/config.dat", &cfg, 0, 0x4000, false);

	no_connection = len > 0 && netreload_none_selected(cfg, len);
	free(cfg);
	if (no_connection)
		hlog("Network: no connection is set up, no restart for it\n");
}

// Called each idle frame of the menu: whether to start HBC again for its
// network. Makes no IOS call: IOS may be what hangs.
static bool network_reload_due(void) {
	netreload_trouble t;

	loader_net_trouble(&t);
	// A cleanup that hangs still counts as initialized: the worker is in it.
	if (loader_tcp_initialized() && !t.hung)
		return false;
	// A reload waits behind a stuck USB drive too: not until it is out.
	if (!netreload_due(&t, &reload_note, time(NULL)) || usbstart_stuck() ||
			usbstart_replug_needed())
		return false;
	return !no_connection;
}

static void refresh_theme(view *v, app_entry *app, u8 *data, u32 data_len) {
	browser_gen_view(BA_REMOVE, NULL);
	view_fade(v, TEX_LAYER_CURSOR + 1, 0, 0, 0, 0, 32, 8);
	leave_busy(true);
	font_clear();
	theme_deinit();
	theme_init(data, data_len);
	config_language();
	widgets_theme_reinit();
	bubbles_theme_reinit();
	view_theme_reinit();
	browser_theme_reinit();
	dialogs_theme_reinit();
	leave_busy(false);
	view_fade(v, TEX_LAYER_CURSOR + 1, 0xff, 0xff, 0xff, 0xff, 31, -8);
	browser_gen_view(BA_REFRESH, app);
	load_text();
}

void main_real(void) {
	view *v_last, *v_current, *v_browser, *v_detail, *v_about;

	u8 fhw;

	u32 bd, bh, bu;
	s8 clicked;
	s16 mm;

#ifdef ENABLE_UPDATES
	s16 update_check = -1;
	bool update_in_progress = false;
	bool update_available = false;
#endif

	app_entry *app_sel;
	bool loading = false;

	loader_result ld_res;
	entry_point ep;
	bool reloced;
	bool ahb_access;
	bool no_ios_reload;
	bool launch_bootmii;
	// Set when a network cleanup hung: HBC leaves through a fresh IOS and
	// starts the installed channel again (only when there is one).
	bool network_reload = false;
	netreload_idle idle = { menu_ms(), menu_ms() };
	bool can_reload;
	u32 contents = 0;

	u64 frame;
	bool exit_about;

	char charbuf[PATH_MAX];
	// What the Message Board's play log calls an app this launches.
	static char launch_name[64], launch_dir[64];

	load_text();

	if (BOOTLOG("settings_load", settings_load())) {
		app_entry_set_prefered(settings.device);
		app_entry_set_sort(settings.sort_order);

		if (settings.browse_mode == 1)
			browser_switch_mode();
	}
	// After the settings: they name the avatar's Mii.
	BOOTLOG_VOID("avatar_init", avatar_init(settings.avatar_mii));

#ifdef ENABLE_UPDATES
	update_check = 60;
#endif

	app_sel = NULL;
	mark("settings");
	v_browser = browser_init();
	mark("browser");
	BOOTLOG_VOID("home_init (ES)", home_init ());
	mark("home");
	// A DOL sent over Wiiload may run as another title: only an installed
	// channel is started again for its network. Asked while the call list can
	// still show an ES that does not answer: this stood between the first frame
	// and the main loop, where a call that never returned left a dead menu.
	can_reload = BOOTLOG("ES_GetTitleContentsCount",
						 ES_GetTitleContentsCount(MY_TITLEID, &contents)) >= 0 && contents;
	// After the last startup IOS call: IOS serves one request at a time, so
	// the play record's NAND write (about 120 ms) would hold up any IOS call
	// made meanwhile. The fade-in below makes none.
	playtime_destroy((u64) hbc_start);
	hlog("The Homebrew Channel %s, IOS%d v%d\n", CHANNEL_BUILD_STR, IOS_GetVersion(),
		 IOS_GetRevision());
	view_bubbles = true;

#ifdef ENABLE_UPDATES
	http_init ();
#endif

	fhw = font_get_y_spacing(FONT_MEMO);

	should_exit = false;
	shutdown = false;
	restart = false;
	priiloader_menu = false;
#ifdef GDBSTUB
	gdb = false;
#endif

	reloced = false;
	ahb_access = false;
	no_ios_reload = false;
	launch_bootmii = false;

	frame = 0;
	exit_about = false;

	v_last = v_current = v_browser;
	v_detail = NULL;
	v_about = NULL;

	bootscreen_menu_up();
	bootlog_menu_up();
	view_fade(v_current, TEX_LAYER_CURSOR + 1, 0xff, 0xff, 0xff, 0xff, 31, -8);

	view_enable_cursor (true);

	devnet_set_init_ms(ticks_to_millisecs(diff_ticks(hbc_start, gettime())));

#ifdef HBC_TEST_SILENT_IOS
	extern volatile bool isfs_test_silent;
	isfs_test_silent = true;
#endif
	while (!should_exit) {
#if defined(HBC_TEST_CRASH) && HBC_TEST_CRASH >= 2
		// Test builds only: a DSI 8 s into the menu (3: and one in the screen).
		if (diff_sec(hbc_start, gettime()) >= 8)
			{ vu32 *volatile bad = (vu32 *) 10; *bad = 0; }
#endif
#ifdef HBC_TEST_MENU_STALL
		// Test builds only: the main loop stops for 30 s, 10 s into the menu
		// (2: with RESET pressed).
		static bool stalled;
		if (!stalled && diff_sec(hbc_start, gettime()) >= 10) {
			stalled = true;
#if HBC_TEST_MENU_STALL >= 2
			reset_cb(0, NULL);
#endif
			BOOTLOG_VOID("test menu stall", usleep(30 * 1000 * 1000));
		}
#endif
		reload_note_came_up();
		// The network failed twice or IOS stopped answering, and nobody is
		// using the menu: HBC starts itself again, once, for a fresh IOS
		// (netreload.h; `hbc.py net-hang wait` turns it off). If that did not
		// help, the TCP thread's own slow retry goes on.
		bool unused = netreload_frame(&idle, menu_ms());
		if (unused && settings.net_hang_reload && can_reload && v_current == v_browser &&
				!loading && !app_entry_is_loading() && !loader_handshaked() &&
				network_reload_due()) {
			hlog("Network: does not start, restarting HBC once\n");
			network_reload = true;
			should_exit = true;
			break;
		}
		// A network cleanup has hung inside IOS (netrecovery.c), or a call
		// made while the network was up: libogc
		// cannot start the network again until HBC starts again, but the
		// menu and app launches carry on without it (an app gets a fresh
		// IOS). Said only when the reload above will not come: it is off, or
		// has been used.
		if (netrecovery_take_hang()) {
			hlog("Network: IOS does not answer, off until HBC starts again\n");
			loader_net_hung();
			if (settings.net_hang_reload && can_reload && network_reload_due())
				continue;
			show_message_timed(v_current, DLGMT_INFO, DLGB_OK,
				"The network stopped responding.\nIt comes back the next time HBC starts.",
				0, NET_POPUP_TIMEOUT_S);
		}
#ifdef GDBSTUB
		if (gdb) {
			gprintf("attach gdb now!\n");
			_break();
			gdb = false;
			SYS_SetResetCallback (reset_cb);
		}
#endif
		memstats(false);

		if (v_current == v_browser) {
			switch (app_entry_action()) {
			case AE_ACT_NONE:
				break;

			case AE_ACT_REMOVE:
				app_sel = browser_sel();
				if (app_sel) {
					memset(settings.app_sel, 0, sizeof(settings.app_sel));
					strncpy(settings.app_sel, app_sel->dirname,
							sizeof(settings.app_sel) - 1);
				}

				bubble_popall();
				browser_gen_view(BA_REMOVE, NULL);
				app_entries_free();
				memstats(true);
				break;

			case AE_ACT_ADD:
				if (strlen(settings.app_sel) > 0)
					app_sel = app_entry_find(settings.app_sel);
				else
					app_sel = NULL;

				view_show_throbber(false);
				browser_gen_view(BA_ADD, app_sel);
				break;
			}

			// Reload apps that developer file requests added or changed, once
			// the requests have gone quiet, on the page shown: the selected app
			// stays selected (else the last app changed is). Each change used
			// to slide to the changed app's page, so an upload of many files
			// looked like the pages cycling.
			char changed[64], sel[64] = "";
			app_entry *added = NULL;
			bool reload = false;

			// While a scan runs the changes stay queued: app_entry_add would
			// block the UI until it ends and could add an app the scan adds too.
			// They are taken on a frame after it.
			while (!app_entry_is_loading() &&
					devnet_take_app_change(changed, sizeof(changed))) {
				if (!reload) {
					app_sel = browser_sel();
					if (app_sel)
						snprintf(sel, sizeof(sel), "%s", app_sel->dirname);
				}
				added = app_entry_add(changed);
				reload = true;
			}
			if (reload) {
				app_sel = sel[0] ? app_entry_find(sel) : NULL;
				browser_gen_view(BA_RELOAD, app_sel ? app_sel : added);
			}
		}

		if (loading != app_entry_is_loading()) {
			loading = !loading;

			view_show_throbber(loading);
		}

		if (loading)
			view_throbber_tickle();

		if ((frame % 30) == 0)
			app_entry_scan();

		view_plot (v_current, DIALOG_MASK_COLOR, &bd, &bh, &bu);
		// Not a held button: one that is stuck, or a remote lying on it, would
		// put off the network's restart above for ever.
		if (bd | bu)
			idle.input_at = menu_ms();
		// hbc.py keeps getting answers while an app's details or About
		// show (the app list signals below, once it knows nothing loads).
		if (v_current != v_browser) {
			loader_signal_threads ();
			browser_reset_repeat();
		}

		frame++;
		if (v_last != v_current) {
			frame = 0;
			v_last = v_current;
		}

		// HOME opens the agent's overlay (home.c), which runs its own frame
		// loop until the user closes it, then says what they picked.
		if (v_current == v_browser && home_requested (bd, bh)) {
			browser_reset_repeat();
			switch (home_show ()) {
			case HOME_ABOUT:
				v_about = dialog_about (v_browser);
				v_current = v_about;
				view_enable_cursor (false);
				dialog_fade (v_current, true);
				exit_about = false;
				break;

			case HOME_BOOTMII:
				launch_bootmii = true;
				should_exit = true;
				break;

			case HOME_SYSTEM_MENU:
				should_exit = true;
				break;

			case HOME_PRIILOADER:
				should_exit = true;
				priiloader_menu = true;
				break;

			case HOME_RESTART:
				should_exit = true;
				restart = true;
				break;

			case HOME_SHUTDOWN:
				should_exit = true;
				shutdown = true;
				break;

			case HOME_NETWORK:
				loader_tcp_restart ();
				break;

			case HOME_PLAYGROUND:
				show_mii_playground ();
				break;

			case HOME_KBDPLAY:
				show_keyboard_playground (v_current);
				break;

			case HOME_NONE:
				break;
			}

			continue;
		}

		if (v_current == v_browser) {
			widget_set_flag (&v_browser->widgets[2], WF_ENABLED,
								loader_gecko_initialized ());

			if (!loader_tcp_initializing ())
				widget_set_flag (&v_browser->widgets[3], WF_ENABLED,
									loader_tcp_initialized ());

			if (loader_tcp_initializing () && (frame % 20 == 0))
				widget_toggle_flag (&v_browser->widgets[3], WF_ENABLED);

			if (bd & PADS_NET_INIT)
				loader_tcp_init ();

#ifdef ENABLE_UPDATES
			if (loader_tcp_initialized () && (update_check > 0))
				update_check--;

			if (update_check == 0) {
				update_check = -1;
				update_in_progress = update_signal ();
			}

			if (update_in_progress) {
				if (!loading && !update_busy(&update_available))
					update_in_progress = false;
			}

			if (update_available) {
				update_available = false;

				reloced = update_execute (v_current, &ep);
				should_exit = reloced;

				continue;
			}
#endif
			// The Mii playground, asked for by the PC (HBCB p); from the
			// HOME menu above.
			if (miiplay_asked()) {
				show_mii_playground();
				continue;
			}
			// The keyboard test, asked for by the PC (HBCB k).
			if (kbdtest_asked()) {
				show_keyboard_test();
				continue;
			}
			// The keyboard playground, asked for by the PC (HBCB y).
			if (kbdplay_asked()) {
				show_keyboard_playground(v_current);
				continue;
			}

			// A on the avatar, not on a button over it: the Mii picker.
			if (avatar_clicked() && view_widget_at_ir(v_browser) < 0) {
				char id[sizeof(settings.avatar_mii)];

				if (show_mii_picker(v_current, avatar_mii_id(), id) >= 0) {
					strcpy(settings.avatar_mii, id);
					avatar_choose(id);
				}
				continue;
			}

			if (bd & PADS_1) {
				dialog_options_result options;
				browser_reset_repeat();
				options = show_options_dialog(v_current);

				if (options.confirmed) {
					// Before the device: its rescan reads the run markers
					// only with badges on.
					settings.new_badges = options.new_badges;
					app_entry_set_sort(options.sort);
					app_entry_set_device(options.device);
					app_entry_set_prefered(options.device);
					settings.progress_arc = options.progress_arc;
					settings.edge_paging = options.edge_paging;
				}

				continue;
			}

			if (bd & PADS_2) {
				browser_reset_repeat();
				browser_switch_mode();
				continue;
			}

			if (browser_set_focus(bd, bh)) {
				continue;
			}

			if (bd & PADS_A) {
				clicked = view_widget_at_ir (v_browser);

				if (clicked == 0) {
					browser_gen_view(BA_PREV, NULL);
					continue;
				}

				if (clicked == 1) {
					browser_gen_view(BA_NEXT, NULL);
					continue;
				}

				if (clicked == 3) {
					loader_tcp_init ();
					continue;
				}

				app_sel = browser_sel();

				if (!app_sel)
					continue;

				v_detail = dialog_app (app_sel, v_browser);
				v_current = v_detail;

				dialog_fade (v_current, true);

				continue;
			}

			if ((bd | bh) & PADS_MINUS)
				browser_gen_view(BA_PREV, NULL);

			if ((bd | bh) & PADS_PLUS)
				browser_gen_view(BA_NEXT, NULL);

			if (loader_handshaked ()) {
				loader_load (&ld_res, v_browser, NULL);

				switch (ld_res.type) {
				case LT_UNKNOWN:
					break;

				case LT_EXECUTABLE:
					if (loader_load_executable(&ep, &ld_res, v_browser)) {
						reloced = true;
						ahb_access = true;
						should_exit = true;
						// The sender's name for it (HBCA), else the file it
						// was sent as; its agent may still name it better.
						if (!devnet_take_upload_name(launch_name, sizeof(launch_name)))
							wiiload_name(launch_name, sizeof(launch_name), &ld_res);
						strlcpy(launch_dir, ld_res.dirname, sizeof(launch_dir));
					}

					break;

				case LT_ZIP_APP:
					if (loader_handle_zip_app(&ld_res, v_browser)) {
						app_sel = app_entry_add(ld_res.dirname);

						if (app_sel)
							browser_gen_view(BA_REFRESH, app_sel);
						memstats(true);
					}

					break;

				case LT_ZIP_THEME:
					refresh_theme(v_current, app_sel, ld_res.data,
									ld_res.data_len);
					devnet_upload_result("theme", NULL, NULL);
					fhw = font_get_y_spacing(FONT_MEMO);
					memstats(true);
					break;
				}

				continue;
			}

			if (!reloced)
				loader_signal_threads ();

			continue;
		}

		if (v_current == v_detail) {
			if (bd & PADS_LEFT)
				view_set_focus_prev (v_current);

			if (bd & PADS_RIGHT)
				view_set_focus_next (v_current);

			mm = 0;
			if (bd & PADS_UP)
				mm += fhw;

			if (bd & PADS_DOWN)
				mm -= fhw;

			mm += controls_sticky() / 8;

			if (v_current->drag && (v_current->drag_widget == 6))
				mm += -v_current->drag_y / 32;

			if (view_back (v_current, bu)) {
				dialog_fade (v_current, false);

				v_current = v_browser;
				view_free (v_detail);
				v_detail = NULL;

				continue;
			}

			widget_scroll_memo_deco (&v_detail->widgets[5], mm);

			if ((bd & PADS_A) && v_detail->focus == 10) {
				dialog_fade (v_current, false);

				v_current = v_browser;
				view_free (v_detail);
				v_detail = NULL;

				continue;
			}

			if ((bd & PADS_A) && v_detail->focus == 8) {
				dialog_fade (v_current, false);

				v_current = v_browser;
				view_free (v_detail);
				v_detail = NULL;

				if (show_message (v_current, DLGMT_CONFIRM, DLGB_YESNO,
									text_delete, 1) == 1)
					continue;

				browser_gen_view(BA_REMOVE, NULL);
				if (!manage_run(v_current, app_sel->dirname, NULL, 0, 0)) {
					sprintf(charbuf, text_error_delete, app_sel->dirname);
					show_message(v_current, DLGMT_ERROR, DLGB_OK, charbuf, 0);
				} else {
					app_entry_remove(app_sel);
					app_sel = NULL;
				}
				browser_gen_view(BA_REFRESH, NULL);

				continue;
			}

			if ((bd & PADS_A) && v_detail->focus == 9) {
				dialog_fade (v_current, false);

				v_current = v_browser;

				view_free (v_detail);
				v_detail = NULL;

				loader_load(&ld_res, v_browser, app_sel);

				switch (ld_res.type) {
				case LT_UNKNOWN:
					break;

				case LT_EXECUTABLE:
					if (loader_load_executable(&ep, &ld_res, v_browser)) {
						reloced = true;

						if (app_sel && app_sel->meta)
						{
							ahb_access = app_sel->meta->ahb_access;
							no_ios_reload = app_sel->meta->no_ios_reload;
						}
						strlcpy(launch_name, app_sel && app_sel->meta && app_sel->meta->name ?
								app_sel->meta->name : app_sel ? app_sel->dirname : "Homebrew",
								sizeof(launch_name));
						strlcpy(launch_dir, app_sel ? app_sel->dirname : "", sizeof(launch_dir));

						should_exit = true;
					}

					break;

				case LT_ZIP_APP:
					free(ld_res.data);
					break;

				case LT_ZIP_THEME:
					refresh_theme(v_current, app_sel, ld_res.data,
									ld_res.data_len);
					break;
				}

				continue;
			}

			continue;
		}

		if (v_current == v_about) {
			if (bd & (PADS_A | PADS_B))
				exit_about = true;

			if (exit_about) {
				dialog_fade (v_current, false);

				v_current = v_browser;
				view_free (v_about);
				v_about = NULL;

				view_enable_cursor (true);

				continue;
			}

			if ((frame > 60 * 2) && (frame % 3) == 0)
				widget_scroll_memo (&v_current->widgets[2], -1);
		}
	}

	gprintf ("exiting\n");
#ifdef HBC_TEST_SILENT_IOS
	isfs_test_silent = false;
#endif
	bootscreen_stop();
	// It may have come up while the HOME menu, left through its Exit, was open.
	reload_note_came_up();

	view_enable_cursor (false);

	if (v_current->sub_view)
		dialog_fade (v_current, false);

	view_fade (v_current, TEX_LAYER_CURSOR + 1, 0, 0, 0, 0, 32, 8);

	// From here the screen is black and IOS is asked without a limit. An app
	// launch or BootMii has no limit: loading them may take long.
	leave_watchdog(network_reload || !(reloced || launch_bootmii) ? LEAVE_CLEANUP_MS : 0);

	WiiDVD_ShutDown();
	controls_deinit();

	app_sel = browser_sel();
	if (app_sel) {
		size_t i, s = strlen(app_sel->dirname);
		memset(settings.app_sel, 0, sizeof(settings.app_sel));
		for (i = 0; i < s && i < sizeof(settings.app_sel) - 1; ++i)
			settings.app_sel[i] = tolower((int) app_sel->dirname[i]);
	}

	// Before an IOS reload or a launch: the play record is cleared, and HBC's
	// session (and the app it launches) goes into the Message Board's play log.
	playtime_leave(reloced ? launch_name : NULL, reloced ? launch_dir : NULL);

	// because the tcp thread is the only one that can block after the exit
	// command is sent, deinit it first. this gives the other threads a chance
	// to do any pending work if the tcp thread does block.
	// A worker stuck in a cleanup cannot stop: park it, so it never runs
	// again over the app, the stub or libogc's unfinished state.
	if (!loader_deinit ())
		loader_tcp_park ();
#ifdef ENABLE_UPDATES
        http_deinit ();
#endif
	app_entry_deinit ();

	gfx_deinit ();
	cursors_deinit ();

	browser_deinit ();

	dialogs_deinit ();
	avatar_deinit ();
	view_deinit ();
	widgets_deinit ();
	font_deinit ();
	theme_deinit();

	settings.sideways_remotes = hbc_agent_sideways_remotes();
	settings.gc_rumble = hbc_agent_gc_rumble();
	settings_save();

	if (network_reload) {
		// Skips the network cleanup that hung: the old worker stays parked
		// with its buffers until the channel starts again.
		leave_watchdog(LEAVE_RELOAD_MS);
		netreload_fill(&reload_note, (u32) time(NULL), 0);
		reload_note_write();
		s32 result = __IOS_LaunchNewIOS(IOS_GetVersion());
		gprintf("network recovery IOS reload: %d\n", result);
		(void) result;
		// The same way back an app takes: this build's stub, told to start
		// the installed channel.
		memcpy((void *) 0x80001800, stub_bin, stub_bin_size);
		*conf_title_id = MY_TITLEID;
		*conf_magic = STUB_MAGIC;
		DCFlushRange((void *) 0x80001800, stub_bin_size);
		DCFlushRange(conf_magic, 16);
		ICInvalidateRange((void *) 0x80001800, stub_bin_size);
		leave_watchdog(0);
		loader_exec((entry_point) 0x80001800);
	}

	if (launch_bootmii) {
		gprintf ("launching BootMii\n");
		__IOS_LaunchNewIOS(BOOTMII_IOS);
	}

	if (reloced) {
		if (!no_ios_reload) {
			if (ahb_access) {
				gprintf ("patching IOS for AHB access post-reload...\n");
				int res = patch_ahbprot_reset();
				if (res)
					gprintf ("patch failed (%d)\n", res);
			}

			gprintf ("reloading to IOS%d...\n", APPS_IOS_VERSION);
			__IOS_LaunchNewIOS(APPS_IOS_VERSION);

			if (ahb_access) {
				gprintf ("reenabling DVD access...\n");
				mask32(0x0D800180, 1<<21, 0);
			}
		} else if (keyboard_pending ()) {
			// The same IOS, still with AHBPROT: only a reload ends the
			// keyboard read, which would land in the app.
			gprintf ("keyboard read pending: reloading IOS%d\n", IOS_GetVersion());
			patch_ahbprot_reset();
			__IOS_LaunchNewIOS(IOS_GetVersion());
			if (ahb_access)
				mask32(0x0D800180, 1<<21, 0);
		}

		gprintf ("branching to %p\n", ep);
		loader_exec (ep);
	}

	leave_watchdog(LEAVE_RESET_MS);
#ifdef HBC_TEST_STUCK_LEAVE
	// Test builds only: the way out never returns.
	for (;;) usleep(50 * 1000);
#endif
	if (shutdown) {
		gprintf ("shutting down\n");
		hbc_leave(HBC_LEAVE_POWER_OFF);
	}

	if (restart) {
		gprintf ("restarting\n");
		hbc_leave(HBC_LEAVE_RESTART);
	}

	// Through Priiloader's "magic word", or its autoboot and "Return to"
	// settings could bring HBC straight back (sdk/hbc_agent/sysmenu.h).
	gprintf ("returning to %s\n", priiloader_menu ? "Priiloader" : "sysmenu");
	hbc_leave(priiloader_menu ? HBC_LEAVE_PRIILOADER_MENU : HBC_LEAVE_SYSTEM_MENU);
}

int main(int argc, char *argv[]) {
	panic_install_exception_screen();
#if BSS_PAD
	__asm__ volatile ("" :: "r" (bss_pad)); // or the linker drops it
#endif
#if defined(HBC_TEST_CRASH) && HBC_TEST_CRASH == 1
	// Test builds only: a DSI before the video is up.
	{ vu32 *volatile bad = (vu32 *) 10; *bad = 0; }
#endif
	hbc_start = gettime();
	devnet_early_init();
	reload_note_read();
	zmem_init();
	main_pre();
	main_real();
	gprintf("uh oh\n");
	return 0;
}
