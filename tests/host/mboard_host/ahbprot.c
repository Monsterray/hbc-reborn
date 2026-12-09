// mboard_log_play on a PC with AHBPROT closed (tests/host/test_mboard.py):
//   ahbprot NAME ID SECONDS
// mboard.c's Wii half built against ogc_stub/gccore.h; AHBPROT reads closed
// (0x0d800064 is 0). Prints the result, then every libogc call it made.

#include <stdio.h>
#include <stdlib.h>

#include "mboard.h"
#include <gccore.h>

static int calls_read32, calls_read16, calls_write16, calls_ios, calls_isfs;

u32 read32(u32 addr) {
	++calls_read32;
	return addr == 0x0d800064 ? 0 : 0xdeadbeef;
}

u16 read16(u32 addr) {
	(void) addr;
	++calls_read16;
	return 0;
}

void write16(u32 addr, u16 val) {
	(void) addr;
	(void) val;
	++calls_write16;
}

s32 IOS_Open(const char *path, u32 mode) {
	(void) path;
	(void) mode;
	++calls_ios;
	return -1;
}

s32 IOS_Close(s32 fd) {
	(void) fd;
	++calls_ios;
	return 0;
}

s32 IOS_Read(s32 fd, void *buf, s32 len) {
	(void) fd;
	(void) buf;
	++calls_ios;
	return len;
}

s32 IOS_Write(s32 fd, const void *buf, s32 len) {
	(void) fd;
	(void) buf;
	++calls_ios;
	return len;
}

s32 IOS_Seek(s32 fd, s32 where, s32 whence) {
	(void) fd;
	(void) whence;
	++calls_ios;
	return where;
}

s32 IOS_Ioctl(s32 fd, s32 cmd, void *in, s32 in_len, void *out, s32 out_len) {
	(void) fd;
	(void) cmd;
	(void) in;
	(void) in_len;
	(void) out;
	(void) out_len;
	++calls_ios;
	return -1;
}

s32 ISFS_Initialize(void) {
	++calls_isfs;
	return 0;
}

s32 ISFS_GetAttr(const char *path, u32 *owner, u16 *group, u8 *attr, u8 *own, u8 *grp, u8 *oth) {
	(void) path;
	(void) owner;
	(void) group;
	(void) attr;
	(void) own;
	(void) grp;
	(void) oth;
	++calls_isfs;
	return -1;
}

s32 ES_GetTitleID(u64 *tid) {
	(void) tid;
	++calls_ios;
	return -1;
}

s32 net_get_mac_address(void *mac_buf) {
	(void) mac_buf;
	++calls_ios;
	return -1;
}

s32 CONF_GetCounterBias(u32 *bias) {
	(void) bias;
	return -1;
}

u64 gettime(void) {
	return 0;
}

void DCFlushRange(void *p, u32 len) {
	(void) p;
	(void) len;
}

void ICInvalidateRange(void *p, u32 len) {
	(void) p;
	(void) len;
}

int main(int argc, char **argv) {
	int res;

	if (argc < 4) {
		fprintf(stderr, "usage: ahbprot NAME ID SECONDS\n");
		return 2;
	}
	res = mboard_log_play(argv[1], argv[2], (uint32_t) strtoul(argv[3], NULL, 10));
	printf("%d read32 %d read16 %d write16 %d ios %d isfs %d\n", res, calls_read32, calls_read16,
		   calls_write16, calls_ios, calls_isfs);
	return 0;
}
