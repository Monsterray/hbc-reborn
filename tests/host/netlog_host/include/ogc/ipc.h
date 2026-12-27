// Host stand-in for libogc's ogc/ipc.h: IOS's out-of-memory result, and the
// calls netjoin.h makes (tests/host/netjoin_host implements them).
#ifndef __IPC_H__
#define __IPC_H__
#include <gctypes.h>
#define IPC_ENOMEM -22   /* newlib's EINVAL is 22 too */
typedef struct { void *data; u32 len; } ioctlv;
typedef s32 (*ipccallback)(s32 result, void *usrdata);
s32 IOS_GetVersion(void);
s32 iosCreateHeap(s32 size);
void *iosAlloc(s32 hid, s32 size);
s32 IOS_OpenAsync(const char *path, u32 mode, ipccallback cb, void *arg);
s32 IOS_CloseAsync(s32 fd, ipccallback cb, void *arg);
s32 IOS_IoctlAsync(s32 fd, s32 cmd, void *in, s32 inlen, void *out, s32 outlen, ipccallback cb, void *arg);
s32 IOS_IoctlvAsync(s32 fd, s32 cmd, s32 in, s32 out, ioctlv *v, ipccallback cb, void *arg);
#endif
