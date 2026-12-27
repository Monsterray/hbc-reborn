/* The libogc stub's functions (ogc/ogc_stub.h), and the rest of the agent
 * that agent.c and overlay.c call but these tests do not build: the safety
 * tools, the way out, DEV > Info, the speaker library and HBC's network
 * code. Each does nothing and returns 0 unless a comment says otherwise; the
 * ones a scenario checks add their name to stub.calls. */

#include "ogc_host.h"

#include "devfile.h"
#include "devstream.h"
#include "discover.h"
#include "tcp.h"
#include "agent_int.h"
#include "../../../sdk/wiispk/wiispk.h"

stub_state stub;
jmp_buf stub_out;

void stub_call(const char *name) {
	size_t n = strlen(stub.calls);

	snprintf(stub.calls + n, sizeof(stub.calls) - n, "%s ", name);
}

void stub_reset(void) {
	memset(&stub, 0, sizeof(stub));
	stub.mode.fbWidth = 640;
	stub.mode.efbHeight = stub.mode.xfbHeight = 480;
	stub.arena2_hi = 0x93400000;
	stub.vsync_limit = 2000;
	stub.net = -ENXIO;
}

#define US(us) ((u64) (us) * TB_TIMER_CLOCK / 1000)

/* ---- the C library calls ogc_host.h takes over ---- */

void stub_exit(int code) {
	stub_call(code ? "exit(nonzero)" : "exit(0)");
	longjmp(stub_out, STUB_OUT_EXIT);
}

int stub_atexit(void (*fn)(void)) { (void) fn; return 0; }
int stub_usleep(unsigned us) {
	stub.now += US(us);
	if (stub.tick)
		stub.tick();
	return 0;
}
int stub_access(const char *path, int mode) { (void) path; (void) mode; return -1; }
int stub_mkdir(const char *path, int mode) { (void) path; (void) mode; return -1; }
struct stub_mallinfo stub_mallinfo(void) { struct stub_mallinfo m = { 0, 0 }; return m; }

/* ---- libogc ---- */

void DCFlushRange(void *p, u32 len) { (void) p; (void) len; }
void DCInvalidateRange(void *p, u32 len) { (void) p; (void) len; }
u64 gettime(void) { return stub.now; }
void settime(u64 t) { stub.now = t; }

/* Recorded, never run. */
s32 LWP_CreateThread(lwp_t *t, void *(*entry)(void *), void *arg, void *stack, u32 size, u8 prio) {
	(void) arg; (void) stack; (void) size; (void) prio;
	stub.last_entry = entry;
	*t = ++stub.threads;
	stub_call("LWP_CreateThread");
	return 0;
}
s32 LWP_JoinThread(lwp_t t, void **value) { (void) t; (void) value; return 0; }
lwp_t LWP_GetSelf(void) { return 0x1000; }
s32 LWP_SetThreadPriority(lwp_t t, u32 prio) { (void) t; (void) prio; return 0; }
void __lwp_queue_append(lwp_queue *q, lwp_node *n) { (void) q; (void) n; }
PPCExcptPanicFn PPCExcptCurPanicFn;
KThread *KThreadGetSelf(void) { static KThread self; return &self; }

void SYS_ResetSystem(s32 reset, u32 type, s32 force) {
	(void) type; (void) force;
	stub_call(reset == SYS_RETURNTOMENU ? "SYS_ResetSystem(menu)" : reset == SYS_RESTART ?
			  "SYS_ResetSystem(restart)" : "SYS_ResetSystem(off)");
}
u32 SYS_GetArena1Size(void) { return 0x100000; }
u32 SYS_GetArena2Size(void) { return 0x1000000; }
void *SYS_GetArena2Hi(void) { return (void *) (uintptr_t) stub.arena2_hi; }
void *SYS_GetArena2Lo(void) { return (void *) (uintptr_t) 0x90100000u; }
void SYS_SetArena2Hi(void *p) { stub.arena2_hi = (u32) (uintptr_t) p; }
s32 IOS_GetVersion(void) { return 58; }
s32 IOS_GetRevision(void) { return 6176; }
s32 CONF_GetAspectRatio(void) { return 0; }
s32 CONF_GetSensorBarPosition(void) { return 0; }
s32 CONF_GetIRSensitivity(void) { return 3; }
s32 CONF_GetCounterBias(u32 *bias) { *bias = 0; return 0; }
u32 __SYS_GetRTC(u32 *t) { *t = 0; return 1; }
void __exception_setreload(int t) { (void) t; }

/* The frame the VI shows is stub.shown; each vertical sync moves the clock a
 * sixtieth of a second, and too many end the scenario (an overlay that never
 * closes). */
void *VIDEO_GetCurrentFramebuffer(void) { return stub.shown; }
GXRModeObj *VIDEO_GetPreferredMode(GXRModeObj *mode) { (void) mode; return &stub.mode; }
void VIDEO_SetBlack(bool black) { stub_call(black ? "VIDEO_SetBlack(true)" : "VIDEO_SetBlack(false)"); }
void VIDEO_Flush(void) {}
void VIDEO_SetNextFramebuffer(void *fb) { (void) fb; }
void VIDEO_WaitVSync(void) {
	stub.now += US(16667);
	if (++stub.vsyncs > stub.vsync_limit)
		longjmp(stub_out, STUB_OUT_VSYNC);
}

s32 EXI_Lock(s32 chan, u32 dev, void *cb) { (void) chan; (void) dev; (void) cb; return 0; }
s32 EXI_Unlock(s32 chan) { (void) chan; return 0; }
s32 EXI_Select(s32 chan, u32 dev, u32 freq) { (void) chan; (void) dev; (void) freq; return 0; }
s32 EXI_Deselect(s32 chan) { (void) chan; return 0; }
s32 EXI_ImmEx(s32 chan, void *buf, u32 len, u32 mode) { (void) chan; (void) buf; (void) len; (void) mode; return 0; }

u32 PAD_ScanPads(void) { return 0; }
u16 PAD_ButtonsDown(int chan) { (void) chan; return 0; }
s8 PAD_StickX(int chan) { (void) chan; return 0; }
s8 PAD_StickY(int chan) { (void) chan; return 0; }

/* Remotes: stub.wpad_up says which are on, stub.wpad[] what they report. */
s32 WPAD_Probe(s32 chan, u32 *type) {
	if (type)
		*type = 0;
	return chan >= 0 && chan < 4 && stub.wpad_up[chan] ? WPAD_ERR_NONE : WPAD_ERR_NO_CONTROLLER;
}
WPADData *WPAD_Data(int chan) { return chan >= 0 && chan < 4 ? &stub.wpad[chan] : NULL; }
u32 WPAD_ButtonsDown(int chan) { return chan >= 0 && chan < 4 ? stub.down[chan] : 0; }
u32 WPAD_ButtonsHeld(int chan) { (void) chan; return 0; }
s32 WPAD_SetMotionPlus(s32 chan, u8 enable) { (void) chan; (void) enable; return 0; }
s32 WPAD_SetDataFormat(s32 chan, s32 fmt) { (void) chan; (void) fmt; return 0; }
s32 WPAD_SetVRes(s32 chan, u32 xres, u32 yres) { (void) chan; (void) xres; (void) yres; return 0; }
s32 WPAD_Rumble(s32 chan, int status) { (void) chan; (void) status; return 0; }
s32 WPAD_ScanPads(void) { return 0; }
u8 WPAD_BatteryLevel(int chan) { (void) chan; return 200; }
s32 WPAD_Disconnect(s32 chan) { (void) chan; return 0; }
s32 WPAD_SetIdleTimeout(u32 seconds) { (void) seconds; return 0; }
s32 WPAD_Search(void) { return 0; }
s32 WPAD_StopSearch(void) { return 0; }
s32 WPAD_StartPairing(void) { return 0; }
void wiiuse_set_ir_sensitivity(wiimote *wm, int level) { (void) wm; (void) level; }
void wiiuse_set_ir_position(wiimote *wm, int pos) { (void) wm; (void) pos; }
void wiiuse_rumble(wiimote *wm, int status) { (void) wm; (void) status; }
void wiiuse_set_leds(wiimote *wm, int leds, void *cb) { (void) wm; (void) leds; (void) cb; }
void wiiuse_set_ir(wiimote *wm, int status) { (void) wm; (void) status; }
void wiiuse_send_next_command(struct wiimote_t *wm) { (void) wm; }

/* No network, or one (stub.net 0) where nobody connects. */
u32 net_gethostip(void) { return 0; }
struct hostent *net_gethostbyname(const char *name) { (void) name; return NULL; }
s32 net_socket(u32 domain, u32 type, u32 protocol) { (void) domain; (void) type; (void) protocol; return -1; }
s32 net_connect(s32 s, struct sockaddr *addr, u32 len) { (void) s; (void) addr; (void) len; return -1; }
s32 net_fcntl(s32 s, u32 cmd, u32 flags) { (void) s; (void) cmd; (void) flags; return 0; }
s32 net_send(s32 s, const void *data, s32 len, u32 flags) { (void) s; (void) data; (void) len; (void) flags; return -1; }
s32 net_recv(s32 s, void *mem, s32 len, u32 flags) { (void) s; (void) mem; (void) len; (void) flags; return -1; }
s32 net_close(s32 s) { (void) s; stub.net_closes++; return 0; }
s32 net_get_status(void) { return stub.net; }
s32 net_init_async(void *cb, void *user) { (void) cb; (void) user; return -ENXIO; }
void net_deinit(void) { stub.net_deinits++; stub.net = -ENETDOWN; }
s32 net_setsockopt(s32 s, u32 level, u32 name, const void *v, u32 len) {
	(void) s; (void) level; (void) name; (void) v; (void) len;
	return 0;
}
s32 net_bind(s32 s, struct sockaddr *sa, u32 len) {
	(void) s; (void) len;
	stub.bound = ((struct sockaddr_in *) sa)->sin_addr.s_addr;
	stub.binds++;
	return 0;
}
s32 net_listen(s32 s, u32 backlog) { (void) s; (void) backlog; return 0; }
s32 tcp_socket(void) { return stub.net ? -1 : 5; }
s32 net_poll(struct pollsd *sds, s32 n, s32 timeout) { (void) sds; (void) n; stub_usleep(timeout * 1000); return 0; }
s32 net_accept(s32 s, struct sockaddr *addr, u32 *len) { (void) s; (void) addr; (void) len; return stub.net ? -ENXIO : -EAGAIN; }

const devoptab_t *devoptab_list[STD_MAX];
int FindDevice(const char *name) { (void) name; return -1; }

/* ---- HBC's network code (channel/channelapp/source) ---- */

devfile_transfer devfile_last;
void devfile_handle(s32 s, const u8 *hdr, s32 prio, s32 restore_prio, devfile_change_fn changed) {
	(void) s; (void) hdr; (void) prio; (void) restore_prio; (void) changed;
}
bool devfile_send_all(s32 s, const void *data, u32 len) { (void) s; (void) data; (void) len; return true; }
bool devfile_reply(s32 s, s32 status, const void *data, u32 len) {
	(void) s; (void) status; (void) data; (void) len;
	return true;
}
void (*devfile_mount_hook)(const char *path);
const char *(*devfile_why_hook)(const char *path);
s32 (*stub_space)(const char *path, devfile_space *out);   /* NULL: nothing mounted */
void devfile_keep_free_count(void) {}
s32 devfile_get_space(const char *path, bool count, devfile_space *out) {
	(void) count;
	return stub_space ? stub_space(path, out) : -ENODEV;
}
void devfile_abort(void) {}
void devstream_release(void) {}
bool tcp_read(s32 s, u8 *buffer, u32 length, const mutex_t *mutex, u32 *progress) {
	(void) s; (void) buffer; (void) length; (void) mutex; (void) progress;
	return false;
}
bool tcp_read_timeout(s32 s, u8 *buffer, u32 length, const mutex_t *mutex, u32 *progress, s32 timeout_ms) {
	(void) s; (void) buffer; (void) length; (void) mutex; (void) progress; (void) timeout_ms;
	return false;
}
bool tcp_write(s32 s, const u8 *buffer, u32 length, const mutex_t *mutex, u32 *progress) {
	(void) s; (void) buffer; (void) length; (void) mutex; (void) progress;
	return false;
}
void tcp_close(s32 s) { (void) s; }
const char *tcp_last_failure(void) { return ""; }
s32 discover_open(void) { return -1; }
s32 discover_poll(s32 fd, u32 netmask, const char *name, bool agent) {
	(void) fd; (void) netmask; (void) name; (void) agent;
	return -1;
}

/* ---- the agent's other files ---- */

void safety_init(const hbc_agent_config *cfg) { (void) cfg; }
void safety_stop(void) {}
void safety_poll(bool from_monitor) { (void) from_monitor; }
void safety_on_death(void) {}
bool safety_stack_hit(u32 exid, u32 dsisr, u32 dar) { (void) exid; (void) dsisr; (void) dar; return false; }
int safety_json(char *buf, int size) { (void) buf; (void) size; return 0; }
bool agent_ahbprot_open(void) { return false; }
bool agent_vwii(void) { return stub.vwii; }   /* HW_CHIPREVID says a Wii U */
/* Priiloader's word as sysmenu.h's hbc_leave() stores it, big-endian and
 * unaligned. */
static u32 prii_word(void) {
	const u8 *p = (const u8 *) (uintptr_t) 0x8132fffbu;

	return (u32) p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

void agent_reset_only(void) {
	stub.prii_at_reset = prii_word();
	stub_call("agent_reset_only");
}
void agent_leave(void) {
	stub.prii_at_leave = prii_word();
	stub_call("agent_leave");
	longjmp(stub_out, STUB_OUT_LEAVE);
}
void __reload(void) {
	stub_call("__reload");
	longjmp(stub_out, STUB_OUT_RELOAD);
}
bool agent_info_gather(void *pages, const struct _gx_rmodeobj *rmode, u32 mask) {
	(void) pages; (void) rmode; (void) mask;
	return true;
}
s32 agent_info_json(char *buf, int size, u32 mask) { (void) buf; (void) size; (void) mask; return 0; }

/* The speaker: no remote handles (so the overlay's LED and IR settings stay
 * off), and wiispk_play answers stub.wiispk_play. */
int wiispk_init(void) { return -1; }
struct wiimote_t *wiispk_wiimote(int chan) { (void) chan; return NULL; }
s16 *wiispk_load_wav(const char *path, int max_s, u32 *out_count) {
	(void) path; (void) max_s; (void) out_count;
	errno = ENOENT;
	return NULL;
}
void wiispk_set_volume(int chan, int volume) { (void) chan; (void) volume; }
int wiispk_play(int chan, const s16 *samples, u32 count, int format) {
	(void) chan; (void) samples; (void) count; (void) format;
	stub_call("wiispk_play");
	return stub.wiispk_play;
}
void wiispk_update(void) {}
bool wiispk_busy(int chan) { (void) chan; return stub.wiispk_play == 0; }
void wiispk_stop(int chan) { (void) chan; stub_call("wiispk_stop"); }
void wiispk_off(int chan) { (void) chan; }
void wiispk_shutdown(void) {}
void wiispk_get_stats(int chan, wiispk_stats *out) { (void) chan; memset(out, 0, sizeof(*out)); }

/* ---- what info.c reads (info_tu.c) ---- */

u32 mfpvr(void) { return 0x00087102; }   /* Broadway */
s32 CONF_GetLanguage(void) { return 1; }
s32 CONF_GetRegion(void) { return 1; }
s32 CONF_GetVideo(void) { return 0; }
s32 CONF_GetSoundMode(void) { return 1; }
s32 CONF_GetProgressiveScan(void) { return 0; }
s32 CONF_GetEuRGB60(void) { return 0; }
s32 CONF_GetPadDevices(conf_pads *pads) { pads->num_registered = 2; return 0; }
u32 VIDEO_HaveComponentCable(void) { return 0; }

/* The Wii Menu's TMD, its version at 0x1dc, when stub.menu is set. */
s32 ES_GetStoredTMDSize(u64 title, u32 *size) {
	(void) title;
	*size = 0x208;
	return stub.menu ? 0 : -106;
}
s32 ES_GetStoredTMD(u64 title, signed_blob *tmd, u32 size) {
	u8 *p = (u8 *) tmd;

	(void) title;
	memset(p, 0, size);
	p[0x1dc] = stub.menu >> 8;
	p[0x1dd] = stub.menu & 0xff;
	return stub.menu ? 0 : -106;
}
s32 ES_GetDeviceID(u32 *id) { *id = 0x0403ac68; return 0; }
s32 ES_GetBoot2Version(u32 *version) { *version = 4; return 0; }

/* setting.txt, as the Wii keeps it (each byte XORed with a rotating key),
 * holding MODEL=stub.model when that is set; no other NAND file. */
s32 ISFS_Initialize(void) { return 0; }
s32 ISFS_Open(const char *path, u8 mode) {
	(void) mode;
	return stub.model[0] && !strcmp(path, "/title/00000001/00000002/data/setting.txt") ? 3 : -106;
}
s32 ISFS_Read(s32 fd, void *buf, u32 len) {
	u8 *p = buf;
	u32 key = 0x73b5dbfa, i;

	if (fd != 3 || len < 256)
		return -101;
	memset(p, 0, 256);
	snprintf((char *) p, 256, "AREA=USA\r\nMODEL=%s\r\nSERNO=123456789\r\n", stub.model);
	for (i = 0; i < 256; ++i) {
		p[i] ^= key & 0xff;
		key = (key << 1) | (key >> 31);
	}
	return 256;
}
s32 ISFS_Close(s32 fd) { (void) fd; return 0; }
s32 ISFS_GetStats(void *stats) { (void) stats; return -1; }
s32 CARD_ProbeEx(s32 chan, s32 *mbits, s32 *sector) { (void) chan; (void) mbits; (void) sector; return -3; }
s32 USB_Initialize(void) { return 0; }
s32 USB_GetDeviceList(usb_device_entry *list, u8 size, u8 cls, u8 *found) {
	(void) list; (void) size; (void) cls;
	*found = 0;
	return 0;
}
s32 IOS_Open(const char *path, u32 mode) { (void) path; (void) mode; return -6; }
s32 IOS_Ioctl(s32 fd, s32 cmd, void *in, s32 inlen, void *out, s32 outlen) {
	(void) fd; (void) cmd; (void) in; (void) inlen; (void) out; (void) outlen;
	return -6;
}
s32 IOS_Ioctlv(s32 fd, s32 cmd, s32 in, s32 out, ioctlv *v) {
	(void) fd; (void) cmd; (void) in; (void) out; (void) v;
	return -6;
}
// netjoin.h (its own test is test_netjoin.py): no memory, so no start.
s32 iosCreateHeap(s32 size) {
	(void) size;
	if (!stub.net_starts++)
		stub.net_start_at = stub.now;
	return -1;
}
void *iosAlloc(s32 hid, s32 size) { (void) hid; (void) size; return NULL; }
s32 IOS_OpenAsync(const char *path, u32 mode, ipccallback cb, void *arg) {
	(void) path; (void) mode; (void) cb; (void) arg; return -6;
}
s32 IOS_CloseAsync(s32 fd, ipccallback cb, void *arg) { (void) fd; (void) cb; (void) arg; return -4; }
s32 IOS_IoctlAsync(s32 fd, s32 cmd, void *in, s32 inlen, void *out, s32 outlen, ipccallback cb, void *arg) {
	(void) fd; (void) cmd; (void) in; (void) inlen; (void) out; (void) outlen; (void) cb; (void) arg;
	return -4;
}
s32 IOS_IoctlvAsync(s32 fd, s32 cmd, s32 in, s32 out, ioctlv *v, ipccallback cb, void *arg) {
	(void) fd; (void) cmd; (void) in; (void) out; (void) v; (void) cb; (void) arg;
	return -4;
}
s32 net_get_mac_address(void *mac) { (void) mac; return -1; }
