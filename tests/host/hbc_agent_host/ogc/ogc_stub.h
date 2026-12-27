/* Just enough of libogc 3 (tuxedo) for sdk/hbc_agent's agent.c, overlay.c,
 * sysmenu.c and info.c to build on a PC (tests/host/hbc_agent_host/ogc_test.c). Every
 * header these files include from libogc is a one-line file in this folder
 * that includes this one. ogc_stub.c defines the functions: most do nothing
 * and return 0; the few a test steers or checks say so there. */

#ifndef HBC_AGENT_OGC_STUB_H
#define HBC_AGENT_OGC_STUB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/types.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef uint8_t ubyte;
typedef unsigned int uint;
#ifdef _WIN32
typedef ptrdiff_t ssize_t;
#endif

#define ATTRIBUTE_ALIGN(n) __attribute__((aligned(n)))

/* processor.h: interrupts and SPRs do nothing on a PC */
#define _CPU_ISR_Disable(level) ((level) = 0)
#define _CPU_ISR_Restore(level) ((void) (level))
#define mfspr(n) 0u
#define mtspr(n, v) ((void) (v))
#define mfmsr() 0u

/* cache.h */
void DCFlushRange(void *p, u32 len);
void DCInvalidateRange(void *p, u32 len);

/* lwp_watchdog.h: the time base runs at 60.75 MHz; the stub's clock moves
 * only when the code waits (usleep, VIDEO_WaitVSync). */
#define TB_TIMER_CLOCK 60750u
#define secs_to_ticks(s) ((u64) (s) * (TB_TIMER_CLOCK * 1000))
#define ticks_to_secs(t) ((u64) (t) / (TB_TIMER_CLOCK * 1000))
#define ticks_to_millisecs(t) ((u64) (t) / TB_TIMER_CLOCK)
#define ticks_to_microsecs(t) ((u64) (t) * 8 / (TB_TIMER_CLOCK / 125))
#define diff_ticks(a, b) ((u64) (b) - (u64) (a))
u64 gettime(void);
void settime(u64 t);

/* lwp: threads are recorded, never run */
typedef u32 lwp_t;
#define LWP_THREAD_NULL 0xffffffffu
#define LWP_PRIO_HIGHEST 127
s32 LWP_CreateThread(lwp_t *t, void *(*entry)(void *), void *arg, void *stack, u32 size, u8 prio);
s32 LWP_JoinThread(lwp_t t, void **value);
lwp_t LWP_GetSelf(void);
s32 LWP_SetThreadPriority(lwp_t t, u32 prio);
typedef struct _lwpnode { struct _lwpnode *next, *prev; } lwp_node;
typedef struct { lwp_node *first, *perm_null, *last; } lwp_queue;
void __lwp_queue_append(lwp_queue *q, lwp_node *n);
typedef u32 mutex_t;

/* tuxedo: the crash hook's chain and the thread the watchdog reads */
typedef struct { u32 gpr[32], cr, lr, ctr, xer, pc, msr; } PPCContext;
typedef void (*PPCExcptPanicFn)(unsigned exid, PPCContext *ctx);
extern PPCExcptPanicFn PPCExcptCurPanicFn;
typedef struct { PPCContext ctx; } KThread;
KThread *KThreadGetSelf(void);

/* system */
#define SYS_RESTART 0
#define SYS_POWEROFF 2
#define SYS_RETURNTOMENU 3
void SYS_ResetSystem(s32 reset, u32 type, s32 force);
u32 SYS_GetArena1Size(void);
u32 SYS_GetArena2Size(void);
void *SYS_GetArena2Hi(void);
void *SYS_GetArena2Lo(void);
void SYS_SetArena2Hi(void *p);
s32 IOS_GetVersion(void);
s32 IOS_GetRevision(void);
#define CONF_ASPECT_16_9 1
#define CONF_SENSORBAR_TOP 1
s32 CONF_GetAspectRatio(void);
s32 CONF_GetSensorBarPosition(void);
s32 CONF_GetIRSensitivity(void);
s32 CONF_GetCounterBias(u32 *bias);

/* video */
typedef struct _gx_rmodeobj { u32 viTVMode; u16 fbWidth, efbHeight, xfbHeight; } GXRModeObj;
void *VIDEO_GetCurrentFramebuffer(void);
GXRModeObj *VIDEO_GetPreferredMode(GXRModeObj *mode);
void VIDEO_SetBlack(bool black);
void VIDEO_Flush(void);
void VIDEO_WaitVSync(void);
void VIDEO_SetNextFramebuffer(void *fb);

/* exi */
#define EXI_CHANNEL_0 0
#define EXI_DEVICE_1 1
#define EXI_SPEED8MHZ 4
#define EXI_WRITE 1
s32 EXI_Lock(s32 chan, u32 dev, void *cb);
s32 EXI_Unlock(s32 chan);
s32 EXI_Select(s32 chan, u32 dev, u32 freq);
s32 EXI_Deselect(s32 chan);
s32 EXI_ImmEx(s32 chan, void *buf, u32 len, u32 mode);

/* GameCube pads */
#define PAD_BUTTON_LEFT 0x0001
#define PAD_BUTTON_RIGHT 0x0002
#define PAD_BUTTON_DOWN 0x0004
#define PAD_BUTTON_UP 0x0008
#define PAD_BUTTON_A 0x0100
#define PAD_BUTTON_B 0x0200
#define PAD_BUTTON_START 0x1000
u32 PAD_ScanPads(void);
u16 PAD_ButtonsDown(int chan);
s8 PAD_StickX(int chan);
s8 PAD_StickY(int chan);

/* WPAD and wiiuse: the fields agent and overlay read */
#define WPAD_ERR_NONE 0
#define WPAD_ERR_NO_CONTROLLER (-1)
#define WPAD_CHAN_ALL (-1)
#define WPAD_FMT_BTNS 0
#define WPAD_FMT_BTNS_ACC 1
#define WPAD_FMT_BTNS_ACC_IR 2
#define WPAD_DATA_ACCEL 0x02
#define WPAD_BUTTON_2 0x0001
#define WPAD_BUTTON_1 0x0002
#define WPAD_BUTTON_B 0x0004
#define WPAD_BUTTON_A 0x0008
#define WPAD_BUTTON_MINUS 0x0010
#define WPAD_BUTTON_HOME 0x0080
#define WPAD_BUTTON_LEFT 0x0100
#define WPAD_BUTTON_RIGHT 0x0200
#define WPAD_BUTTON_DOWN 0x0400
#define WPAD_BUTTON_UP 0x0800
#define WPAD_BUTTON_PLUS 0x1000
#define WPAD_NUNCHUK_BUTTON_Z (0x0001 << 16)
#define WPAD_NUNCHUK_BUTTON_C (0x0002 << 16)
#define WPAD_CLASSIC_BUTTON_UP (0x0001 << 16)
#define WPAD_CLASSIC_BUTTON_LEFT (0x0002 << 16)
#define WPAD_CLASSIC_BUTTON_B (0x0040 << 16)
#define WPAD_CLASSIC_BUTTON_A (0x0010 << 16)
#define WPAD_CLASSIC_BUTTON_HOME (0x0800 << 16)
#define WPAD_CLASSIC_BUTTON_DOWN (0x4000 << 16)
#define WPAD_CLASSIC_BUTTON_RIGHT (0x8000u << 16)
enum { EXP_NONE, EXP_NUNCHUK, EXP_CLASSIC, EXP_GUITAR_HERO_3, EXP_WII_BOARD, EXP_MOTION_PLUS };
#define WIIUSE_IR_ABOVE 0
#define WIIUSE_IR_BELOW 1
#define WIIMOTE_LED_1 0x10

typedef struct { u8 x, y; } vec2b_t;
typedef struct { vec2b_t max, min, center, pos; float ang, mag; } joystick_t;
typedef struct {
	int type;
	union {
		struct { joystick_t js; } nunchuk;
		struct { joystick_t ljs, rjs; } classic;
		struct { s16 rx, ry, rz; } mp;
	};
} expansion_t;
typedef struct {
	int valid;
	float x, y, angle;
	u32 vres[2];
} ir_t;
typedef struct {
	s16 err;
	u32 data_present;
	u32 btns_h, btns_d;
	ir_t ir;
	struct { u16 x, y, z; } accel;
	struct { float roll, pitch, yaw; } orient;
	struct { float x, y, z; } gforce;
	expansion_t exp;
} WPADData;

enum { CMD_READY, CMD_SENT, CMD_DONE };
struct cmd_blk_t {
	lwp_node node;
	ubyte data[48];
	u32 len, state;
	struct cmd_blk_t *next;
};
typedef struct wiimote_t {
	int state;
	ubyte leds;
	ir_t ir;
	expansion_t exp;
	struct cmd_blk_t *cmd_head, *cmd_tail;
	lwp_queue cmdq;
} wiimote;

s32 WPAD_Probe(s32 chan, u32 *type);
WPADData *WPAD_Data(int chan);
s32 WPAD_SetMotionPlus(s32 chan, u8 enable);
s32 WPAD_SetDataFormat(s32 chan, s32 fmt);
s32 WPAD_SetVRes(s32 chan, u32 xres, u32 yres);
s32 WPAD_Rumble(s32 chan, int status);
s32 WPAD_ScanPads(void);
u32 WPAD_ButtonsDown(int chan);
u32 WPAD_ButtonsHeld(int chan);
u8 WPAD_BatteryLevel(int chan);
s32 WPAD_Disconnect(s32 chan);
s32 WPAD_SetIdleTimeout(u32 seconds);
s32 WPAD_Search(void);
s32 WPAD_StopSearch(void);
s32 WPAD_StartPairing(void);
void wiiuse_set_ir_sensitivity(wiimote *wm, int level);
void wiiuse_set_ir_position(wiimote *wm, int pos);
void wiiuse_rumble(wiimote *wm, int status);
void wiiuse_set_leds(wiimote *wm, int leds, void *cb);
void wiiuse_set_ir(wiimote *wm, int status);

/* network.h */
#define AF_INET 2
#define PF_INET AF_INET
#define SOCK_DGRAM 2
#define SOL_SOCKET 0xffff
#define SO_REUSEADDR 4
#define INADDR_ANY 0
#ifndef F_GETFL
#define F_GETFL 3
#define F_SETFL 4
#endif
#define htons(x) ((u16) ((((x) & 0xff) << 8) | (((x) >> 8) & 0xff)))
struct in_addr { u32 s_addr; };
struct sockaddr { u8 sa_len, sa_family; char sa_data[14]; };
struct sockaddr_in { u8 sin_len, sin_family; u16 sin_port; struct in_addr sin_addr; char sin_zero[8]; };
struct hostent { char *h_name; char **h_aliases; u16 h_addrtype, h_length; char **h_addr_list; };
struct pollsd { s32 socket; u32 events, revents; };
u32 net_gethostip(void);
struct hostent *net_gethostbyname(const char *name);
s32 net_socket(u32 domain, u32 type, u32 protocol);
s32 net_connect(s32 s, struct sockaddr *addr, u32 len);
s32 net_fcntl(s32 s, u32 cmd, u32 flags);
s32 net_send(s32 s, const void *data, s32 len, u32 flags);
s32 net_recv(s32 s, void *mem, s32 len, u32 flags);
s32 net_close(s32 s);
s32 net_setsockopt(s32 s, u32 level, u32 name, const void *v, u32 len);
s32 net_bind(s32 s, struct sockaddr *sa, u32 len);
s32 net_listen(s32 s, u32 backlog);
s32 net_get_status(void);
s32 net_init_async(void *cb, void *user);
void net_deinit(void);
s32 net_poll(struct pollsd *sds, s32 n, s32 timeout);
s32 net_accept(s32 s, struct sockaddr *addr, u32 *len);

/* sys/iosupport.h: stdout and stderr go through devoptab_list */
struct _reent;
typedef struct {
	const char *name;
	ssize_t (*write_r)(struct _reent *r, void *fd, const char *ptr, size_t len);
} devoptab_t;
enum { STD_IN, STD_OUT, STD_ERR, STD_MAX = 16 };
extern const devoptab_t *devoptab_list[STD_MAX];
int FindDevice(const char *name);

/* info.c (DEV > Info, HBCH): the System page's sources answer from stub_state
 * (ogc_host.h); the rest answer "nothing there". */
#define TB_CORE_CLOCK 729000000u
u32 mfpvr(void);
#define VI_NON_INTERLACE 1
#define VI_PROGRESSIVE 2
#define VI_PAL 1
#define CONF_VIDEO_PAL 1
#define CONF_VIDEO_MPAL 2
typedef struct { u8 num_registered; } conf_pads;
s32 CONF_GetLanguage(void);
s32 CONF_GetRegion(void);
s32 CONF_GetVideo(void);
s32 CONF_GetSoundMode(void);
s32 CONF_GetProgressiveScan(void);
s32 CONF_GetEuRGB60(void);
s32 CONF_GetPadDevices(conf_pads *pads);
u32 VIDEO_HaveComponentCable(void);
typedef u32 signed_blob;
s32 ES_GetStoredTMDSize(u64 title, u32 *size);
s32 ES_GetStoredTMD(u64 title, signed_blob *tmd, u32 size);
s32 ES_GetDeviceID(u32 *id);
s32 ES_GetBoot2Version(u32 *version);
#define ISFS_OPEN_READ 1
s32 ISFS_Initialize(void);
s32 ISFS_Open(const char *path, u8 mode);
s32 ISFS_Read(s32 fd, void *buf, u32 len);
s32 ISFS_Close(s32 fd);
s32 ISFS_GetStats(void *stats);
s32 CARD_ProbeEx(s32 chan, s32 *mbits, s32 *sector);
#define USB_CLASS_HID 3
typedef struct { s32 device_id; u16 vid, pid; u32 token; } usb_device_entry;
s32 USB_Initialize(void);
s32 USB_GetDeviceList(usb_device_entry *list, u8 size, u8 cls, u8 *found);
#define IPC_OPEN_NONE 0
typedef struct { void *data; u32 len; } ioctlv;
s32 IOS_Open(const char *path, u32 mode);
s32 IOS_Ioctl(s32 fd, s32 cmd, void *in, s32 inlen, void *out, s32 outlen);
s32 IOS_Ioctlv(s32 fd, s32 cmd, s32 in, s32 out, ioctlv *v);
typedef s32 (*ipccallback)(s32 result, void *usrdata);
s32 iosCreateHeap(s32 size);
void *iosAlloc(s32 hid, s32 size);
s32 IOS_OpenAsync(const char *path, u32 mode, ipccallback cb, void *arg);
s32 IOS_CloseAsync(s32 fd, ipccallback cb, void *arg);
s32 IOS_IoctlAsync(s32 fd, s32 cmd, void *in, s32 inlen, void *out, s32 outlen, ipccallback cb, void *arg);
s32 IOS_IoctlvAsync(s32 fd, s32 cmd, s32 in, s32 out, ioctlv *v, ipccallback cb, void *arg);
s32 net_get_mac_address(void *mac);

/* malloc.h: newlib's memalign and mallinfo, on the PC's heap (its size_t is
 * 32 bits on the Wii, so the fields are too) */
#define memalign(align, size) malloc(size)
#define mallinfo stub_mallinfo
struct stub_mallinfo { u32 arena, fordblks; };
struct stub_mallinfo stub_mallinfo(void);

#endif
