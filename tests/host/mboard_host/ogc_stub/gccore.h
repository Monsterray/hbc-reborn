// Just enough of libogc for sdk/mboard/mboard.c's Wii half to build on a PC
// (tests/host/mboard_host/ahbprot.c defines these and counts the calls).
#ifndef MBOARD_OGC_STUB_H
#define MBOARD_OGC_STUB_H

#include <stdint.h>
#include <stdlib.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
typedef int64_t s64;

#define ATTRIBUTE_ALIGN(n) __attribute__((aligned(n)))
#define IPC_OPEN_READ 1
#define IPC_OPEN_RW 3
#define memalign(align, size) malloc(size)

s32 IOS_Open(const char *path, u32 mode);
s32 IOS_Close(s32 fd);
s32 IOS_Read(s32 fd, void *buf, s32 len);
s32 IOS_Write(s32 fd, const void *buf, s32 len);
s32 IOS_Seek(s32 fd, s32 where, s32 whence);
s32 IOS_Ioctl(s32 fd, s32 cmd, void *in, s32 in_len, void *out, s32 out_len);
s32 ISFS_Initialize(void);
s32 ISFS_GetAttr(const char *path, u32 *owner, u16 *group, u8 *attr, u8 *own, u8 *grp, u8 *oth);
s32 ES_GetTitleID(u64 *tid);
s32 CONF_GetCounterBias(u32 *bias);
u64 gettime(void);
u32 read32(u32 addr);
u16 read16(u32 addr);
void write16(u32 addr, u16 val);
void DCFlushRange(void *p, u32 len);
void ICInvalidateRange(void *p, u32 len);

#endif
