/* Just enough of libogc for sdk/slotled/slotled.c's Wii half to build on a
 * PC (tests/host/slotled_host/main.c defines these). */
#ifndef SLOTLED_OGC_STUB_H
#define SLOTLED_OGC_STUB_H

#include <gctypes.h>
#include <time.h>

typedef u32 syswd_t;
typedef void (*alarmcallback)(syswd_t alarm, void *arg);

#define _CPU_ISR_Disable(isr) ((isr) = 0)
#define _CPU_ISR_Restore(isr) ((void)(isr))

s32 SYS_CreateAlarm(syswd_t *alarm);
s32 SYS_RemoveAlarm(syswd_t alarm);
s32 SYS_CancelAlarm(syswd_t alarm);
s32 SYS_SetAlarm(syswd_t alarm, const struct timespec *t, alarmcallback cb, void *arg);
s32 SYS_SetPeriodicAlarm(syswd_t alarm, const struct timespec *start, const struct timespec *period,
                         alarmcallback cb, void *arg);
s32 IOS_Open(const char *path, u32 mode);
s32 IOS_Close(s32 fd);
s32 IOS_Read(s32 fd, void *buf, s32 len);
s32 IOS_Write(s32 fd, const void *buf, s32 len);
s32 IOS_Seek(s32 fd, s32 where, s32 whence);
s32 IOS_Ioctl(s32 fd, s32 cmd, void *in, s32 in_len, void *out, s32 out_len);
s32 STM_SetLedMode(u32 mode);
s32 CONF_GetLength(const char *name);
s32 CONF_Get(const char *name, void *buf, u32 len);

#endif
