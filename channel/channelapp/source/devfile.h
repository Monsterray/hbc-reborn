#ifndef _DEVFILE_H_
#define _DEVFILE_H_

#include <stddef.h>
#include <gctypes.h>

#include "devstream.h"
#include "devfile_name.h"
#include "devfile_rm.h"

// HBCF header byte 5 for op 'g': the client accepts zlib frames.
#define DEVNET_FLAG_COMPRESS 0x01
#define DEVNET_FLAG_REPLACE 0x02    // op R: replace a file at the destination

// The most recent file transfer, for the status reply.
typedef struct {
	char op;
	u32 bytes;
	u64 total;
	devstream_stats st;
} devfile_transfer;

extern devfile_transfer devfile_last;

// The file transfer in progress, for a menu to show: 'p' for one into the
// Wii, 'g' for one out of it, 'd' for a delete, with the app-relative path
// (or parent folder and name outside apps/) and its bytes moved of total (0
// until known); for a delete, the requested name and entries deleted of all
// (0 while they are counted). 0 when there is none.
char devfile_progress(const char **name, u32 *done, u32 *total);

// Called after a put or delete of path succeeds.
typedef void (*devfile_change_fn)(const char *path);

// Set by a host that mounts devices on demand (HBC: a drive other than the
// one its app list comes from); called with each valid path before use.
extern void (*devfile_mount_hook)(const char *path);
// Set by the same host: what is on the drive path names when it is plugged
// in but could not be mounted ("MBR types 07 (NTFS/exFAT)"), else NULL.
extern const char *(*devfile_why_hook)(const char *path);

// A mounted device's size, in bytes.
typedef struct {
	u64 total, free;
	u32 cluster;
	bool counted;   // free was counted from the FAT, not taken from the volume's note
} devfile_space;

// The size of the device path is on ("sd:/..."): 0, -ENODEV when it is not
// mounted (this never mounts one), or the file system's own error. Every
// free-space reading goes through here: a bare statvfs() on libogc2's libfat
// throws away the running count (see devfile.c). A FAT32 volume whose note
// says "unknown" is counted, which takes seconds on a big one. count counts
// in any case; when it cannot, counted is false.
s32 devfile_get_space(const char *path, bool count, devfile_space *out);

// Mends libogc2's and libogc 1.x's libfat for the app's own statvfs calls;
// the agent calls it once at its start.
void devfile_keep_free_count(void);

// Set by a host that can read a card past its FAT cache (HBC, for op H):
// card_open mounts a second, uncached volume of the device path names and
// writes path's name on it to out, returning 0 or the negative errno op H
// answers (ENOTSUP, ENODEV); card_close unmounts it after a 0. Without
// them op H answers ENOSYS.
extern s32 (*devfile_card_open)(const char *path, char *out, size_t size);
extern void (*devfile_card_close)(void);

// Runs the HBCF request whose 16-byte header is hdr on socket s. The calling
// thread runs at prio (and the transfer worker with it) until the request
// ends, then returns to restore_prio.
void devfile_handle(s32 s, const u8 *hdr, s32 prio, s32 restore_prio,
					devfile_change_fn changed);

// Blocking send of all of data; see devfile.c for why.
bool devfile_send_all(s32 s, const void *data, u32 len);
// Reply header (s32 status, u32 length) plus payload.
bool devfile_reply(s32 s, s32 status, const void *data, u32 len);

// Stops a running file request and waits (up to 3 s) for it to unwind.
void devfile_abort(void);
bool devfile_aborted(void);
// Priority of the thread running the current request, for its worker.
s32 devfile_prio(void);

#endif
