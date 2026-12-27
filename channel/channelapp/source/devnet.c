// Developer network requests on the Wiiload port: status, SD/USB files, the
// app log target and crash reports. The loader thread calls devnet_handle()
// for each accepted local connection; see docs/devnet.md for the wire format.
// File requests themselves run in devfile.c, shared with sdk/hbc_agent.

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ogcsys.h>
#include <ogc/machine/processor.h>
#include <ogc/lwp_watchdog.h>
#include <network.h>
#include <zlib.h>

#include "../config.h"
#include "../build_tag.h"
#include "appentry.h"
#include "bootlog.h"
#include "usbstart.h"
#include "devfile.h"
#include "devnet.h"
#include "loader.h"
#include "miires.h"
#include "avatar.h"
#include "miipick.h"
#include "miiplay.h"
#include "kbdtest.h"
#include "kbdplay.h"
#include "dialogs.h"
#include "controls.h"
#include "tcp.h"
#include "zmem.h"
#include "usbmsd.h"
#include "view.h"
#include "xml.h"

#define HBC_NETLOG_LAYOUT_ONLY
#include "../../../sdk/hbc_netlog/hbc_netlog.h"
#include "../../../sdk/hbc_agent/hbc_agent.h"
#include "../../../sdk/hbc_agent/portable.h"

static const char *device_names[DEVICE_COUNT] = { "sd", "usb", "carda", "cardb", "usb2" };
static u32 log_ip;
static u16 log_port;

// The crash an agent-enabled app recorded before returning here, if any,
// and the MEM2 copy of the log target, both taken at startup.
static hbc_crash_block crash;
static bool have_crash;
static hbc_netlog_block kept;
// The next Wiiload upload's name, from its sender (HBCA), and when it came.
#define UPLOAD_NAME_TTL_S 120
static char upload_name[64];
static u16 upload_name_len;  // with the file after the name's NUL, if any
static u32 upload_flags;
static u64 upload_name_at;
// What became of the last upload (HBCS "upload"), counted from 1.
static struct {
	u32 seq;
	const char *result, *error;
	char text[96];
	u64 at;
} upload;

// The last app's output, kept by its agent as it stopped (HBCL).
static hbc_lastlog_block lastlog;
static bool have_lastlog;

// App folders changed by file requests, for the menu to reload.
#define CHANGES 8
static char changes[CHANGES][64];
static u32 change_count;
static u64 change_last;
#define CHANGE_QUIET_MS 1000
// A file request is running: its change is not noted until it ends, so a
// pending reload waits for it (a slow upload is no quiet gap).
static volatile bool file_request_open;

// HBCS "app_list": the list as shown, which the menu notes as it draws it
// (devnet_note_app_list), so this thread never reads the entries themselves.
static char app_list[640];
static u32 app_list_slides, app_list_reloads;

static u32 init_ms;
// Startup steps (devnet_boot_mark), for HBCS "startup".
#define BOOT_MARKS 20
static struct {
	const char *name;
	u32 ms;
} boot_marks[BOOT_MARKS];
static u32 boot_count;
static u64 boot_start;

#define MS(t) ((u32) ticks_to_millisecs (t))

static u16 get_u16(const u8 *p) {
	return (p[0] << 8) | p[1];
}

static const char *exception_name(u32 exid) {
	static const char *names[] = {
		NULL, "reset", "machine check", "DSI", "ISI", "interrupt", "alignment",
		"program", "floating point", "decrementer", NULL, NULL, "system call",
		"trace", NULL, "performance monitor", NULL, NULL, NULL, "breakpoint"
	};

	if (exid < sizeof(names) / sizeof(names[0]) && names[exid])
		return names[exid];
	return "unknown";
}

// Printable ASCII, with no JSON quoting needed: anything else becomes '?'.
static void json_text(char *out, const char *in, size_t max) {
	size_t i;

	for (i = 0; i + 1 < max && in[i]; ++i)
		out[i] = in[i] >= 0x20 && in[i] < 0x7f && in[i] != '"' && in[i] != '\\' ? in[i] : '?';
	out[i] = 0;
}

static const char *crash_kind(u32 kind) {
	static const char *names[] = { "exception", "fatal", "hang", "assert", "abort", "stack" };
	return kind < 6 ? names[kind] : "exception";
}

static const char *way_out_name(u32 way) {
	static const char *names[] = { "not_checked", "stub", "es_launch", "reset", "stm_reset",
								   "stub_anyway" };
	return way < 6 ? names[way] : "unknown";
}

static const char *lastlog_why(u32 why) {
	static const char *names[] = { "exit", "exception", "fatal", "hang", "abort", "stack",
								   "power" };
	return why < 7 ? names[why] : "unknown";
}

// ,"crash":{...} or ,"crash":null
static s32 crash_json(char *buf, size_t size) {
	char app[sizeof(crash.app) + 1];
	int n;
	u32 i;

	n = 0;
	if (!have_crash)
		return agent_jcat(buf, &n, size, ",\"crash\":null");

	// Keep the name printable and free of JSON quoting.
	for (i = 0; i < sizeof(crash.app) && crash.app[i]; ++i)
		app[i] = crash.app[i] >= 0x20 && crash.app[i] < 0x7f &&
				crash.app[i] != '"' && crash.app[i] != '\\' ? crash.app[i] : '?';
	app[i] = 0;

	{
		char reason[HBC_CRASH_REASON + 1];

		json_text(reason, crash.reason, sizeof(reason));
		agent_jcat(buf, &n, size, ",\"crash\":{\"kind\":\"%s\",\"code\":%u,\"reason\":\"%s\",",
				crash_kind(crash.kind), (unsigned) crash.code, reason);
	}
	agent_jcat(buf, &n, size,
			"\"app\":\"%s\",\"exception\":%u,\"name\":\"%s\","
			"\"pc\":\"%08x\",\"lr\":\"%08x\",\"msr\":\"%08x\",\"cr\":\"%08x\","
			"\"ctr\":\"%08x\",\"dar\":\"%08x\",\"dsisr\":\"%08x\",\"sp\":\"%08x\","
			"\"uptime_ms\":%u,\"frames\":[",
			app, (unsigned) crash.exception, exception_name(crash.exception), (unsigned) crash.pc,
			(unsigned) crash.lr, (unsigned) crash.msr, (unsigned) crash.cr, (unsigned) crash.ctr,
			(unsigned) crash.dar, (unsigned) crash.dsisr, (unsigned) crash.sp,
			(unsigned) crash.uptime_ms);
	for (i = 0; i < HBC_CRASH_FRAMES && crash.frames[i]; ++i)
		agent_jcat(buf, &n, size, "%s\"%08x\"", i ? "," : "", (unsigned) crash.frames[i]);
	return agent_jcat(buf, &n, size, "],\"way_out\":\"%s\"}", way_out_name(crash.way_out));
}

// What the HOME overlay (home.c, via sdk/hbc_agent) cost the last time.
int agent_overlay_cost_json(char *buf, int size);
// The open HOME overlay's menu and focus, for scripted key presses.
int agent_overlay_state(char *buf, int size);
// Each Wii Remote's command queue, as the overlay sees it.
int agent_remote_diag(char *buf, int size);

// n plus what a piece of the status added, kept inside the buffer: a
// piece cut short is cut, the next ones write nothing (the app list alone
// can be kilobytes; past the end, size - n wrapped round and they wrote on).
static s32 grow(s32 n, size_t size, int add) {
	n += add > 0 ? add : 0;
	return n < (s32) size ? n : (s32) size - 1;
}

// grow() for a piece that leaves the object whole but for its closing
// brace: a reply cut later ends here (agent_json_mark, agent_json_end).
static s32 whole(int *mark, s32 n, size_t size, int add) {
	n = grow(n, size, add);
	agent_json_mark(n, size + AGENT_JSON_TAIL, mark);
	return n;
}

// The parts go in up to size - AGENT_JSON_TAIL; a reply that does not fit
// ends at its last whole member with "truncated":true, as the agent's does.
static s32 status_json(char *buf, size_t bufsize) {
	size_t size = bufsize - AGENT_JSON_TAIL;
	u32 level;
	bool mounted[DEVICE_COUNT] = { false };
	int active = app_entry_get_status(mounted);
	// newlib's heap spans MEM1 and MEM2, so mallinfo's "used" figure counts
	// the gap between them; only the free figure is meaningful.
	struct mallinfo heap = mallinfo();
	u32 ip = TCP_CALL("address", net_gethostip());
	int i, n, mark = 0;

	n = grow(0, size, snprintf(buf, size,
			"{\"version\":\"%s\",\"proto\":%d,\"ios\":%d,\"ios_revision\":%d,"
			"\"ahbprot\":%s,\"arena1_free\":%u,\"arena2_free\":%u,"
			"\"heap_free\":%u,\"tcp_stack_used\":%u,"
			"\"tcp_stack_size\":%u,\"init_ms\":%u,\"scan_ms\":%u,"
			"\"ip\":\"%u.%u.%u.%u\",\"net_starts\":%u,\"apps\":%u,\"device\":",
			CHANNEL_BUILD_STR, DEVNET_PROTO, IOS_GetVersion(), IOS_GetRevision(),
			read32(0x0d800064) == 0xffffffff ? "true" : "false",
			SYS_GetArena1Size(), SYS_GetArena2Size(),
			heap.fordblks, loader_tcp_stack_used(),
			LD_THREAD_STACKSIZE, init_ms, app_entry_scan_ms,
			ip >> 24, (ip >> 16) & 0xff, (ip >> 8) & 0xff, ip & 0xff,
			(unsigned) loader_net_starts(), entry_count));
	if (active >= 0 && active < DEVICE_COUNT)
		n = whole(&mark, n, size, snprintf(buf + n, size - n, "\"%s\"", device_names[active]));
	else
		n = whole(&mark, n, size, snprintf(buf + n, size - n, "null"));

	// Only the active device is mounted; the others are last seen inserted.
	n = grow(n, size, snprintf(buf + n, size - n, ",\"inserted\":["));
	for (i = 0; i < DEVICE_COUNT; ++i)
		if (mounted[i] || i == active)
			n = grow(n, size, snprintf(buf + n, size - n, "%s\"%s\"",
					buf[n - 1] == '[' ? "" : ",", device_names[i]));

	if (log_port)
		n = whole(&mark, n, size, snprintf(buf + n, size - n, "],\"log\":\"%u.%u.%u.%u:%u\"",
				log_ip >> 24, (log_ip >> 16) & 0xff, (log_ip >> 8) & 0xff,
				log_ip & 0xff, log_port));
	else
		n = whole(&mark, n, size, snprintf(buf + n, size - n, "],\"log\":null"));

	if (devfile_last.op)
		n = whole(&mark, n, size, snprintf(buf + n, size - n, ",\"last\":{\"op\":\"%c\",\"bytes\":%u,"
				"\"wire\":%u,\"ms\":%u,\"net_ms\":%u,\"disk_ms\":%u,\"cpu_ms\":%u}",
				devfile_last.op, devfile_last.bytes, devfile_last.st.wire, MS(devfile_last.total),
				MS(devfile_last.st.net), MS(devfile_last.st.disk), MS(devfile_last.st.cpu)));
	// IOS's USB module did not answer at the start: HBC went on without USB.
	// replug_needed: the drive is still in, so launches are guarded.
	n = whole(&mark, n, size, snprintf(buf + n, size - n,
			",\"usb_stuck\":%s,\"usb_unplugged\":%s,\"replug_needed\":%s,\"remotes_off\":%s",
			usbstart_stuck() ? "true" : "false", usbstart_unplugged() ? "true" : "false",
			usbstart_replug_needed() ? "true" : "false",
			usbstart_remotes_off() ? "true" : "false"));
	n = whole(&mark, n, size, snprintf(buf + n, size - n, ",\"zlib_mem\":\"%s\",\"zlib_peak\":%u,\"zlib_heap\":%u,"
			"\"tcp_last_failure\":\"%s\"", zmem_where(), zmem_peak(), zmem_heap_peak(),
			tcp_last_failure()));
	n = whole(&mark, n, size, tcp_longest_json(buf + n, size - n));
	n = grow(n, size, snprintf(buf + n, size - n, ",\"startup\":{"));
	for (i = 0; i < (int) boot_count; ++i)
		n = grow(n, size, snprintf(buf + n, size - n, "%s\"%s\":%u", i ? "," : "",
				boot_marks[i].name, boot_marks[i].ms));
	n = whole(&mark, n, size, snprintf(buf + n, size - n, "}"));
	n = whole(&mark, n, size, crash_json(buf + n, size - n));
	n = whole(&mark, n, size, usbmsd_json(buf + n, size - n));
	n = grow(n, size, snprintf(buf + n, size - n, ",\"unmountable\":{"));
	for (i = 0; i < DEVICE_COUNT; ++i)
		if (app_entry_mount_why(i))
			n = grow(n, size, snprintf(buf + n, size - n, "%s\"%s\":\"%s\"", buf[n - 1] == '{' ? "" : ",",
						  device_names[i], app_entry_mount_why(i)));
	n = whole(&mark, n, size, snprintf(buf + n, size - n, "}"));
	if (upload.seq) {
		char text[sizeof(upload.text)];

		json_text(text, upload.text, sizeof(text));
		n = whole(&mark, n, size, snprintf(buf + n, size - n, ",\"upload\":{\"seq\":%u,\"result\":\"%s\","
				"\"error\":%s%s%s,\"text\":\"%s\",\"ago_ms\":%u}", (unsigned) upload.seq,
				upload.result, upload.error ? "\"" : "", upload.error ? upload.error : "null",
				upload.error ? "\"" : "", text, MS(diff_ticks(upload.at, gettime()))));
	} else {
		n = whole(&mark, n, size, snprintf(buf + n, size - n, ",\"upload\":null"));
	}
	if (have_lastlog)
		n = whole(&mark, n, size, snprintf(buf + n, size - n, ",\"lastlog\":{\"why\":\"%s\",\"bytes\":%u}",
				lastlog_why(lastlog.why), (unsigned) lastlog.len));
	else
		n = whole(&mark, n, size, snprintf(buf + n, size - n, ",\"lastlog\":null"));
	n = whole(&mark, n, size, agent_overlay_cost_json(buf + n, size - n));
	n = whole(&mark, n, size, agent_overlay_state(buf + n, size - n));
	n = whole(&mark, n, size, snprintf(buf + n, size - n, ",\"transfer_style\":\"%s\"", view_transfer_style()));
	n = whole(&mark, n, size, snprintf(buf + n, size - n, ",\"net_hang\":\"%s\"",
			settings.net_hang_reload ? "reload" : "wait"));
	// The Wii's clock, the one file times (op L, S) come from.
	n = whole(&mark, n, size, snprintf(buf + n, size - n, ",\"time\":%lld", (long long) time(NULL)));
	// Since HBC started, as an agent's HBCS says: hbc.py send tells a new
	// HBC (an app ran and came back, or HBC was sent) from the one it sent to.
	n = whole(&mark, n, size, snprintf(buf + n, size - n, ",\"uptime_ms\":%u", (unsigned) devnet_boot_ms()));
	{
		// The Mii beside the app list (avatar.c).
		avatar_info av;
		char name[2 * sizeof(av.name)];

		avatar_get_info(&av);
		json_text(name, av.name, sizeof(name));
		n = grow(n, size, snprintf(buf + n, size - n, ",\"avatar\":{\"state\":\"%s\",\"mii\":\"%s\","
					  "\"slot\":%d,\"frame_us\":%u,\"draw_us\":%u,\"gpu_us\":%u,\"interval_us\":%u,"
					  "\"light\":\"%s\",\"pinned\":%s,\"mask\":%d,\"smooth\":%s,\"frames\":%u,\"bad\":%u,"
					  "\"bad_at\":\"%s\"",
					  av.state, name, av.slot, (unsigned) av.frame_us, (unsigned) av.draw_us,
					  (unsigned) av.gpu_us, (unsigned) av.interval_us, av.light,
					  av.pinned ? "true" : "false", av.mask, av.smooth ? "true" : "false",
					  (unsigned) av.frames, (unsigned) av.bad, av.bad_at));
		n = grow(n, size, avatar_anims_json(buf + n, size - n));
		n = whole(&mark, n, size, snprintf(buf + n, size - n, "}"));
	}
	n = whole(&mark, n, size, miipick_status_json(buf + n, size - n));
	n = whole(&mark, n, size, miiplay_status_json(buf + n, size - n));
	n = whole(&mark, n, size, kbdtest_status_json(buf + n, size - n));
	n = whole(&mark, n, size, kbdplay_status_json(buf + n, size - n));
	n = whole(&mark, n, size, dialogs_options_json(buf + n, size - n));
	_CPU_ISR_Disable(level);
	n = whole(&mark, n, size, snprintf(buf + n, size - n, ",\"app_list\":{%s,\"slides\":%u,\"reloads\":%u}",
				  app_list[0] ? app_list : "\"sort\":null,\"order\":[]",
				  app_list_slides, app_list_reloads));
	_CPU_ISR_Restore(level);
	n = grow(n, size, snprintf(buf + n, size - n, ",\"remotes\":"));
	n = whole(&mark, n, size, agent_remote_diag(buf + n, size - n));
	// Last: the longest, and a list cut short loses only its own end.
	n = whole(&mark, n, size, usbstart_ehci_json(buf + n, size - n - 1));
	n = whole(&mark, n, size, bootlog_json(buf + n, size - n - 1));
	n = grow(n, size, snprintf(buf + n, size - n, "}"));

	return agent_json_end(buf, n, bufsize, mark);
}

// Note the app folder a change under "<active device>:/apps/<name>" touched.
static void note_app_change(const char *path) {
	bool mounted[DEVICE_COUNT];
	int active = app_entry_get_status(mounted);
	const char *p, *name;
	char dirname[64];
	size_t len;
	u32 level, i;

	if (active < 0 || active >= DEVICE_COUNT)
		return;
	len = strlen(device_names[active]);
	if (strncasecmp(path, device_names[active], len) ||
			strncasecmp(path + len, ":/apps/", 7))
		return;

	// Any write under apps holds a pending reload back: an upload of a
	// whole folder reloads it once, after its last file.
	_CPU_ISR_Disable(level);
	change_last = gettime();
	_CPU_ISR_Restore(level);

	name = path + len + 7;
	p = strchr(name, '/');
	len = p ? (size_t) (p - name) : strlen(name);
	if (!len || len >= sizeof(dirname))
		return;
	// A file deeper in the folder, or one the list does not show, changes
	// nothing there (an app's own data, a save).
	if (p && p[1] && (strchr(p + 1, '/') ||
			(strcasecmp(p + 1, app_fn_boot_dol) && strcasecmp(p + 1, app_fn_boot_elf) &&
			 strcasecmp(p + 1, app_fn_meta) && strcasecmp(p + 1, app_fn_icon) &&
			 strcasecmp(p + 1, app_fn_theme))))
		return;
	memcpy(dirname, name, len);
	dirname[len] = 0;

	_CPU_ISR_Disable(level);
	for (i = 0; i < change_count; ++i)
		if (!strcasecmp(changes[i], dirname))
			break;
	if (i == change_count && change_count < CHANGES)
		strcpy(changes[change_count++], dirname);
	_CPU_ISR_Restore(level);
}

void devnet_note_app_list(bool reload) {
	static const char *sorts[] = { "name", "date", "custom" };
	static char list[sizeof(app_list)];
	app_sort sort = app_entry_get_sort();
	u32 i, level;
	int n;

	n = snprintf(list, sizeof(list), "\"sort\":\"%s\",\"order\":[",
				 (u32) sort < 3 ? sorts[sort] : "?");
	// Folder names, as many as fit (json_text keeps them printable).
	for (i = 0; i < entry_count && entries[i]; ++i) {
		char name[64];

		json_text(name, entries[i]->dirname, sizeof(name));
		if (n + strlen(name) + 8 >= sizeof(list))
			break;
		n += snprintf(list + n, sizeof(list) - n, "%s\"%s\"", i ? "," : "", name);
	}
	snprintf(list + n, sizeof(list) - n, "]");

	_CPU_ISR_Disable(level);
	strcpy(app_list, list);
	if (reload)
		app_list_reloads++;
	else
		app_list_slides++;
	_CPU_ISR_Restore(level);
}

bool devnet_take_app_change(char *dirname, size_t size) {
	bool found = false;
	u32 level;

	_CPU_ISR_Disable(level);
	if (change_count && !file_request_open &&
			ticks_to_millisecs(diff_ticks(change_last, gettime())) >= CHANGE_QUIET_MS) {
		strncpy(dirname, changes[0], size - 1);
		dirname[size - 1] = 0;
		memmove(changes[0], changes[1], --change_count * sizeof(changes[0]));
		found = true;
	}
	_CPU_ISR_Restore(level);
	return found;
}

// The low-memory block is for the next app; the MEM2 copy outlives the title
// launch that brings the installed channel back after that app.
static void set_log_target(u32 ip, u16 port) {
	hbc_netlog_block *low = (hbc_netlog_block *) HBC_NETLOG_ADDR;
	hbc_netlog_block *keep = (hbc_netlog_block *) HBC_NETLOG_KEEP_ADDR;

	log_ip = ip;
	log_port = port;
	hbc_netlog_fill(low, ip, port);
	DCFlushRange(low, sizeof(*low));
	hbc_netlog_fill(keep, ip, port);
	DCFlushRange(keep, sizeof(*keep));
}

bool devnet_handle(s32 s, const u8 *hdr, u32 client_ip) {
	// Static: the loader thread, the only caller, has an 8 KB stack.
	static char json[24576];

	// `hbc.py key` and `screen`: HOME-overlay presses and the TV picture,
	// answered by the agent that draws HBC's HOME menu (home.c).
	s64 t0 = tcp_call_begin(TCP_SEND_CALL_MS);
	bool handled = hbc_agent_handle(s, hdr);

	tcp_call_end(NULL, t0);
	if (handled)
		return true;

	if (!memcmp(hdr, "HBCS", 4)) {
		s32 n = status_json(json, sizeof(json));
		devfile_reply(s, 0, json, n);
		return true;
	}

	// HBCT: header bytes 4-15, a transfer line style name, for tests.
	// HBCB: header bytes 4-5, a count of keys that follow: HBC's own menu
	// pressed from the PC (`hbc.py buttons`), one a frame: u d l r (the
	// D-pad), a b 1 2 + -, m for A on the avatar (the Mii picker), p
	// for the Mii playground, k for the keyboard test (its next field while
	// it is open), s to suspend or resume its keyboard and c to switch its
	// keyboard between kbdui's controls and the Wii Menu's; y opens the
	// keyboard playground.
	if (!memcmp(hdr, "HBCB", 4)) {
		static const char keys[] = "udlrab12+-";
		static const u32 pads[] = { PADS_UP, PADS_DOWN, PADS_LEFT, PADS_RIGHT, PADS_A,
									PADS_B, PADS_1, PADS_2, PADS_PLUS, PADS_MINUS };
		char buf[64];
		u16 len = get_u16(hdr + 4);
		int i, res = 0;

		if (!len || len > sizeof(buf) || !tcp_read(s, (u8 *) buf, len, NULL, NULL)) {
			devfile_reply(s, -EINVAL, NULL, 0);
			return true;
		}
		for (i = 0; i < len && !res; ++i) {
			const char *k = buf[i] ? strchr(keys, buf[i]) : NULL;

			if (buf[i] == 'm')
				avatar_ask_picker();
			else if (buf[i] == 'p')
				miiplay_ask();
			else if (buf[i] == 'k')
				kbdtest_ask();
			else if (buf[i] == 's')
				kbdtest_ask_suspend();
			else if (buf[i] == 'c')
				kbdtest_ask_controls();
			else if (buf[i] == 'y')
				kbdplay_ask();
			else if (!k)
				res = -EINVAL;
			else if (!controls_queue_press(pads[k - keys]))
				res = -ENOSPC;
		}
		devfile_reply(s, res, NULL, 0);
		return true;
	}

	// HBCD: header bytes 4-5, the length of the name that follows: the
	// avatar plays that animation of the Mii Channel body once (`hbc.py anim`).
	if (!memcmp(hdr, "HBCD", 4)) {
		char name[24];
		u16 len = get_u16(hdr + 4);

		if (!len || len >= sizeof(name) || !tcp_read(s, (u8 *) name, len, NULL, NULL)) {
			devfile_reply(s, -EINVAL, NULL, 0);
			return true;
		}
		name[len] = 0;
		avatar_play(name);
		devfile_reply(s, 0, NULL, 0);
		return true;
	}

	// HBCG: the avatar's light (byte 4), pin (5), face size (6-7: 1 picks it)
	// and edges (8), each 0 to keep it (avatar_set, `hbc.py avatar`).
	if (!memcmp(hdr, "HBCG", 4)) {
		devfile_reply(s, avatar_set((char) hdr[4], (char) hdr[5], get_u16(hdr + 6), (char) hdr[8]) ? 0 : -EINVAL,
					  NULL, 0);
		return true;
	}

	// HBCR: header byte 4, 'r' or 'w': what a network that fails twice or
	// hangs does, reload the channel once (netreload.h) or wait for the next
	// start (`hbc.py net-hang`).
	// Saved with the other settings when HBC exits or launches an app.
	if (!memcmp(hdr, "HBCR", 4)) {
		if (hdr[4] != 'r' && hdr[4] != 'w') {
			devfile_reply(s, -EINVAL, NULL, 0);
			return true;
		}
		settings.net_hang_reload = hdr[4] == 'r';
		devfile_reply(s, 0, NULL, 0);
		return true;
	}

	if (!memcmp(hdr, "HBCT", 4)) {
		char style[13];

		memcpy(style, hdr + 4, 12);
		style[12] = 0;
		devfile_reply(s, view_force_transfer_style(style) ? 0 : -EINVAL, NULL, 0);
		return true;
	}

	if (!memcmp(hdr, "HBCF", 4)) {
		// The UI thread outranks the loader; run transfers above it. The
		// thread mostly waits on IOS, so the menu keeps drawing meanwhile.
		u32 level;

		file_request_open = true;
		devfile_handle(s, hdr, DEVNET_THREAD_PRIO, LD_THREAD_PRIO, note_app_change);
		_CPU_ISR_Disable(level);
		change_last = gettime();   // the quiet second starts as it ends
		file_request_open = false;
		_CPU_ISR_Restore(level);
		return true;
	}

	if (!memcmp(hdr, "HBCC", 4)) {
		have_crash = false;
		devfile_reply(s, 0, NULL, 0);
		return true;
	}

	if (!memcmp(hdr, "HBCA", 4)) {
		// The name of the Wiiload upload that follows, for the Message
		// Board's play log: hbc.py sends the app's folder or file name.
		// Flags (protocol 6): DEVNET_UPLOAD_YES installs a ZIP unasked.
		// A NUL and the file may follow the name, for the receive dialog;
		// an older HBC keeps it but reads only the name.
		char name[sizeof(upload_name)];
		u16 len = get_u16(hdr + 4), flags = get_u16(hdr + 6);
		u32 level;

		if ((!len && !flags) || len >= sizeof(name) ||
				(len && !tcp_read(s, (u8 *) name, len, NULL, NULL))) {
			devfile_reply(s, -EINVAL, NULL, 0);
			return true;
		}
		name[len] = 0;
		_CPU_ISR_Disable(level);
		memcpy(upload_name, name, len + 1);
		upload_name_len = len;
		upload_flags = flags;
		upload_name_at = gettime();
		_CPU_ISR_Restore(level);
		devfile_reply(s, 0, NULL, 0);
		return true;
	}

	if (!memcmp(hdr, "HBCL", 4)) {
		// The kept log: a header line, then the text. The agent answers the
		// same request with a running app's log so far ("live").
		static char reply[64 + HBC_LASTLOG_SIZE];
		char app[sizeof(lastlog.app) + 1];
		int n;

		if (!have_lastlog) {
			devfile_reply(s, -ENOENT, NULL, 0);
			return true;
		}
		json_text(app, lastlog.app, sizeof(app));
		n = snprintf(reply, 64, "HBCL 1 %s %u %s\n", lastlog_why(lastlog.why),
				(unsigned) lastlog.uptime_ms, app);
		memcpy(reply + n, lastlog.text, lastlog.len);
		devfile_reply(s, 0, reply, n + lastlog.len);
		return true;
	}

	if (!memcmp(hdr, "HBCM", 4)) {
		// HOME > HBC > Save Wii Menu art, from the PC (`hbc.py mii-faces`): the
		// reply is the toast's text, status 0 or the error.
		char msg[64];
		s32 res = miires_save(msg, sizeof(msg));

		if (res >= 0)
			avatar_reload();

		devfile_reply(s, res < 0 ? res : 0, msg, strlen(msg));
		return true;
	}

	if (!memcmp(hdr, "HBCN", 4)) {
		u16 port = get_u16(hdr + 4);

		set_log_target(client_ip, port);
		devfile_reply(s, 0, NULL, 0);
		return true;
	}

	return false;
}

const hbc_crash_block *devnet_crash_taken(void) {
	return have_crash ? &crash : NULL;
}

void devnet_early_init(void) {
	hbc_crash_block *cb = (hbc_crash_block *) HBC_CRASH_ADDR;
	hbc_netlog_block *keep = (hbc_netlog_block *) HBC_NETLOG_KEEP_ADDR;

	boot_start = gettime();
	// A crash an agent recorded before returning here: keep it for the
	// status reply, and clear it so it is reported once.
	DCInvalidateRange(cb, sizeof(*cb));
	if (cb->magic == HBC_CRASH_MAGIC && cb->version == HBC_CRASH_VERSION &&
			cb->check == hbc_crash_check(cb)) {
		memcpy(&crash, cb, sizeof(crash));
		// The way out, from an agent of 1.10.18 on; before, the stub, unchecked.
		if (crash.way_magic != HBC_CRASH_WAY_MAGIC || crash.way_check != hbc_crash_way_check(&crash))
			crash.way_out = HBC_WAY_NOT_CHECKED;
		have_crash = true;
	} else if (cb->magic == HBC_CRASH_MAGIC && cb->version == 1 &&
			((u32 *) cb)[HBC_CRASH_V1_WORDS] == hbc_check_words(cb, HBC_CRASH_V1_WORDS)) {
		// An app built with an older agent: an exception, with no reason.
		memset(&crash, 0, sizeof(crash));
		memcpy(&crash, cb, 4 * HBC_CRASH_V1_WORDS);
		crash.kind = HBC_CRASH_EXCEPTION;
		have_crash = true;
	}
	memset(cb, 0, sizeof(*cb));
	DCFlushRange(cb, sizeof(*cb));

	{
		hbc_lastlog_block *lb = (hbc_lastlog_block *) HBC_LASTLOG_ADDR;

		DCInvalidateRange(lb, sizeof(*lb));
		if (lb->magic == HBC_LASTLOG_MAGIC && lb->version == HBC_LASTLOG_VERSION &&
				lb->len <= HBC_LASTLOG_SIZE && lb->check == hbc_lastlog_check(lb)) {
			memcpy(&lastlog, lb, sizeof(lastlog));
			have_lastlog = true;
		}
		// Once only: an app without the agent must not inherit this one.
		memset(lb, 0, 64);
		DCFlushRange(lb, 64);
	}

	DCInvalidateRange(keep, sizeof(*keep));
	memcpy(&kept, keep, sizeof(kept));
}

void devnet_init(void) {
	hbc_netlog_block *block = (hbc_netlog_block *) HBC_NETLOG_ADDR;

	// hbc.py's file requests reach a drive other than the app list's.
	devfile_mount_hook = app_entry_mount_for;
	devfile_why_hook = app_entry_mount_why_for;
	// Op H reads the card past the FAT cache.
	devfile_card_open = app_entry_card_open;
	devfile_card_close = app_entry_card_close;

	// A target registered before the last app launch: still in low memory
	// when a loader started this HBC directly, only in the MEM2 copy after
	// a title launch (which clears low memory).
	DCInvalidateRange(block, sizeof(*block));
	if (hbc_netlog_valid(block))
		set_log_target(block->ip, block->port);
	else if (hbc_netlog_valid(&kept))
		set_log_target(kept.ip, kept.port);
}

bool devnet_take_upload_name(char *out, size_t size) {
	bool have;
	u32 level;

	_CPU_ISR_Disable(level);
	have = upload_name[0] && upload_name_at &&
			diff_sec(upload_name_at, gettime()) < UPLOAD_NAME_TTL_S;
	if (have)
		strlcpy(out, upload_name, size);
	upload_name[0] = 0;
	_CPU_ISR_Restore(level);
	return have;
}

bool devnet_upload_caption(char *out, size_t size) {
	bool have;
	u32 level;
	size_t n;

	_CPU_ISR_Disable(level);
	have = upload_name[0] && upload_name_at &&
			diff_sec(upload_name_at, gettime()) < UPLOAD_NAME_TTL_S;
	if (have) {
		n = strlen(upload_name);
		strlcpy(out, n + 1 < upload_name_len ? upload_name + n + 1 : upload_name,
				size);
	}
	_CPU_ISR_Restore(level);
	return have;
}

u32 devnet_upload_flags(void) {
	u32 flags, level;

	_CPU_ISR_Disable(level);
	flags = upload_name_at && diff_sec(upload_name_at, gettime()) < UPLOAD_NAME_TTL_S ?
			upload_flags : 0;
	_CPU_ISR_Restore(level);
	return flags;
}

void devnet_upload_result(const char *result, const char *error, const char *text) {
	u32 level;

	_CPU_ISR_Disable(level);
	upload.result = result;
	upload.error = error;
	strlcpy(upload.text, text ? text : "", sizeof(upload.text));
	upload.at = gettime();
	upload.seq++;
	// The sender's name and flags were for this upload alone; a launched
	// app's name goes on to the play log (devnet_take_upload_name).
	if (strcmp(result, "launched"))
		upload_name[0] = 0;
	upload_flags = 0;
	_CPU_ISR_Restore(level);
}

const char *devnet_lastlog_app(void) {
	static char app[sizeof(lastlog.app) + 1];

	if (!have_lastlog || !lastlog.app[0])
		return NULL;
	json_text(app, lastlog.app, sizeof(app));
	return app;
}

void devnet_set_init_ms(u32 ms) {
	init_ms = ms;
}

u32 devnet_boot_ms(void) {
	return ticks_to_millisecs(diff_ticks(boot_start, gettime()));
}

const char *devnet_last_boot_mark(u32 *ms) {
	const char *name = NULL;
	u32 level;

	_CPU_ISR_Disable(level);
	if (boot_count) {
		name = boot_marks[boot_count - 1].name;
		*ms = boot_marks[boot_count - 1].ms;
	}
	_CPU_ISR_Restore(level);
	return name;
}

void devnet_boot_mark(const char *name) {
	u32 ms = devnet_boot_ms();
	u32 level;

	_CPU_ISR_Disable(level);
	if (boot_count < BOOT_MARKS) {
		boot_marks[boot_count].name = name;
		boot_marks[boot_count].ms = ms;
		boot_count++;
	}
	_CPU_ISR_Restore(level);
}
