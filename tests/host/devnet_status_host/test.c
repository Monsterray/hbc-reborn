/* HBC's own HBCS reply (status_json in channel/channelapp/source/devnet.c)
 * on the PC, for tests/host/test_devnet_status.py. The test copies the part
 * of devnet.c from its statics to the end of status_json into
 * devnet_status_part.c; this file gives it stand-ins for what it calls, with
 * every optional member present, and builds it into every buffer size from
 * 32 bytes to past the whole reply. usbmsd_json is usbmsd.c's own, copied
 * into usbmsd_json_part.c; `test usbmsd` builds it alone into every size
 * from 1 byte. Each reply is printed as "JSON <size> <n> <text>"; `test`
 * with no argument exits 2. */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "portable.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
typedef int64_t s64;

/* sdk/hbc_agent/hbc_agent.h and hbc_netlog.h, as far as devnet.c reads them. */
#define HBC_CRASH_REASON 47
#define HBC_CRASH_FRAMES 8
typedef struct {
	u32 kind, code, exception, pc, lr, msr, cr, ctr, dar, dsisr, sp, uptime_ms, way_out;
	u32 frames[HBC_CRASH_FRAMES];
	char app[32], reason[HBC_CRASH_REASON + 1];
} hbc_crash_block;
typedef struct { u32 why, len; } hbc_lastlog_block;
typedef struct { u32 ip; } hbc_netlog_block;

/* libogc */
#define ticks_to_millisecs(t) ((u64) (t) / 60750)
static u64 gettime(void) { return 607500; }
static u64 diff_ticks(u64 a, u64 b) { return b - a; }
static u32 net_gethostip(void) { return 0xc0a808d5; }
static int IOS_GetVersion(void) { return 58; }
static int IOS_GetRevision(void) { return 6176; }
static u32 read32(u32 addr) { return addr ? 0xffffffff : 0; }
static u32 SYS_GetArena1Size(void) { return 4080; }
static u32 SYS_GetArena2Size(void) { return 50599776; }
#define _CPU_ISR_Disable(level) ((level) = 1)
#define _CPU_ISR_Restore(level) ((void) (level))
struct mallinfo { unsigned fordblks; };
static struct mallinfo mallinfo(void) { struct mallinfo m = { 116032 }; return m; }

/* HBC's own files */
#define CHANNEL_BUILD_STR "1.16.6+1.gtest"
#define DEVNET_PROTO 10
#define LD_THREAD_STACKSIZE 8192u
#define DEVICE_COUNT 5
static u32 entry_count = 14, app_entry_scan_ms = 300;
static int app_entry_get_status(bool *mounted) { mounted[0] = mounted[1] = true; return 0; }
static const char *app_entry_mount_why(int i) { return i == 1 ? "no FAT partition" : i == 4 ? "busy" : NULL; }
static unsigned loader_tcp_stack_used(void) { return 2824; }
static unsigned loader_net_starts(void) { return 1; }
static struct {
	char op;
	u32 bytes;
	u64 total;
	struct { u32 wire; u64 net, disk, cpu; } st;
} devfile_last = { 'p', 5328444, 3674 * 60750ull, { 2663251, 1881 * 60750ull, 3292 * 60750ull, 164 * 60750ull } };
static bool usbstart_stuck(void) { return false; }
static bool usbstart_unplugged(void) { return true; }
static bool usbstart_replug_needed(void) { return false; }
static bool usbstart_remotes_off(void) { return false; }
static const char *zmem_where(void) { return "mem2"; }
static unsigned zmem_peak(void) { return 45000; }
static unsigned zmem_heap_peak(void) { return 300000; }
static unsigned zmem_mem1_unused(void) { return 2736; }
#define TCP_CALL(op, expr) (expr)
static const char *tcp_last_failure(void) { return "none"; }
static int tcp_longest_json(char *buf, int size) {
	return snprintf(buf, size, ",\"net_longest\":{\"op\":\"recv\",\"ms\":120},\"accepts\":7");
}
/* usbmsd.c's usbmsd_json, copied by the test into usbmsd_json_part.c, over
 * its drives: one mounted, one that found none. */
#define USBMSD_DRIVES 2
typedef struct {
	u16 vid, pid;
	u8 lun;
	bool usb2, mounted;
	const char *why;
	u16 why_vid, why_pid;
	s32 why_code;
	u32 write_ms;
	s32 fail_code;
	u32 fail_ms, fail_sector;
	bool fail_write;
} drive;
static drive drives[USBMSD_DRIVES] = {
	{ 0x0781, 0x5567, 0, true, true, NULL, 0, 0, 0, 1850, -10008, 10003, 4096, true },
	{ 0, 0, 0, false, false, "no answer to INQUIRY", 0x152d, 0x0578, -7022, 0, 0, 0, 0, false },
};
#include "usbmsd_json_part.c"
static const char *view_transfer_style(void) { return "bar"; }
static struct { bool net_hang_reload; } settings = { true };
static u32 devnet_boot_ms(void) { return 98765; }
typedef struct {
	const char *state, *bad_at, *light;
	char name[22];
	int slot, mask;
	bool pinned, smooth;
	u32 frame_us, draw_us, gpu_us, interval_us, frames, bad;
} avatar_info;
static void avatar_get_info(avatar_info *av) {
	memset(av, 0, sizeof(*av));
	av->state = "shown";
	av->bad_at = "none";
	av->light = "mid";
	av->mask = 128;
	strcpy(av->name, "Monty \"M\"");
	av->slot = 3;
}
static int avatar_anims_json(char *buf, int size) {
	return agent_jcat(buf, &(int) { 0 }, size, ",\"anims\":[\"wait\",\"walk\",\"run\"]");
}
static int miipick_status_json(char *buf, int size) {
	return agent_jcat(buf, &(int) { 0 }, size, ",\"mii_picker\":{\"open\":false,\"miis\":12}");
}
static int miiplay_status_json(char *buf, int size) {
	return agent_jcat(buf, &(int) { 0 }, size, ",\"playground\":{\"open\":false,\"tab\":\"faces\"}");
}
static int kbdtest_status_json(char *buf, int size) {
	return agent_jcat(buf, &(int) { 0 }, size, ",\"kbdtest\":{\"open\":false}");
}
static int kbdplay_status_json(char *buf, int size) {
	return agent_jcat(buf, &(int) { 0 }, size, ",\"kbdplay\":{\"open\":false}");
}
static int dialogs_options_json(char *buf, int size) {
	return agent_jcat(buf, &(int) { 0 }, size, ",\"options\":{\"open\":false}");
}
int agent_overlay_cost_json(char *buf, int size) {
	return agent_jcat(buf, &(int) { 0 }, size, ",\"overlay\":{\"frames\":60,\"avg_us\":4100}");
}
int agent_overlay_state(char *buf, int size) {
	return agent_jcat(buf, &(int) { 0 }, size, ",\"overlay_ui\":{\"menu\":1,\"focus\":2}");
}
int agent_remote_diag(char *buf, int size) {
	return agent_jcat(buf, &(int) { 0 }, size, "[{\"chan\":0,\"queue\":0},{\"chan\":1,\"queue\":2}]");
}
/* Both drop or cut themselves to stay JSON, as usbstart.c and bootlog.c do. */
static int usbstart_ehci_json(char *buf, int size) {
	int n = snprintf(buf, size, ",\"ehci\":\"00080001 00001000 0e1a3000\"");
	return n > 0 && n < size ? n : 0;
}
static int bootlog_json(char *buf, int size) {
	int n = snprintf(buf, size, ",\"calls\":{\"total\":2,\"dropped\":0,\"list\":[{\"call\":\"ios\"}]}");
	return n > 0 && n < size ? n : 0;
}

#include "devnet_status_part.c"

static void fill(void) {
	static const char *marks[] = { "video", "fat", "net", "scan" };
	u32 i;

	log_ip = 0xc0a80893;
	log_port = 4405;
	have_crash = true;
	crash.kind = 3;
	crash.code = 2;
	strcpy(crash.reason, "no check-in for 10 s");
	strcpy(crash.app, "Wii64 \"beta\"");
	crash.exception = 3;
	crash.pc = 0x80004000;
	for (i = 0; i < 5; ++i)
		crash.frames[i] = 0x80010000 + i * 0x40;
	crash.way_out = 1;
	upload.seq = 4;
	upload.result = "ok";
	upload.error = "ENOSPC";
	strcpy(upload.text, "Installed \"Wii64\"");
	have_lastlog = true;
	lastlog.why = 3;
	lastlog.len = 4096;
	for (i = 0; i < 4; ++i) {
		boot_marks[i].name = marks[i];
		boot_marks[i].ms = 100 * (i + 1);
	}
	boot_count = 4;
	snprintf(app_list, sizeof(app_list), "\"sort\":\"name\",\"order\":[\"wii64\",\"wiistation\",\"usbloadergx\"]");
	app_list_slides = 2;
	app_list_reloads = 1;
}

int main(int argc, char **argv) {
	static char all[8192];
	int size, whole, start;
	bool usb;

	if (argc < 2 || (strcmp(argv[1], "status") && strcmp(argv[1], "usbmsd"))) {
		fprintf(stderr, "usage: test status|usbmsd\n");
		return 2;
	}
	usb = !strcmp(argv[1], "usbmsd");
	fill();
	whole = usb ? usbmsd_json(all, sizeof(all)) : status_json(all, sizeof(all));
	// usbmsd_json alone from 1 byte, as status_json hands it what is left.
	start = usb ? 1 : 32;
	for (size = start; size < whole + 40; ++size) {
		char *buf = malloc(size);   // exactly size: AddressSanitizer sees a write past it
		int n = usb ? usbmsd_json(buf, size) : status_json(buf, size);

		if (n < 0 || n >= size || !memchr(buf, 0, size) || (size_t) n != strlen(buf)) {
			printf("FAIL %s: size %d: n %d, %d characters\n", argv[1], size, n,
				   memchr(buf, 0, size) ? (int) strlen(buf) : -1);
			return 1;
		}
		printf("JSON %d %d %s\n", size, n, buf);
		free(buf);
	}
	printf("PASS %s\n", argv[1]);
	return 0;
}
