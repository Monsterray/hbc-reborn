// IOS's NAND permission check, lifted around HBC's own Wii Menu file access.
// playtime.c (the Message Board's play log) and miires.c (the Mii faces) both
// use it, from different threads, so it counts: the first unlock patches, the
// last relock puts the check back.

#include <string.h>

#include <ogcsys.h>
#include <ogc/machine/processor.h>

#include "nandperm.h"

#define MEM2_PROT 0x0D8B420A

// In IOS's FS module: `cmp r3, r1; beq allowed`. The patch makes the branch
// unconditional (beq -> b). The same signature is patched by other homebrew
// (libruntimeiospatch).
static const u8 perm_check[] = { 0x42, 0x8B, 0xD0, 0x01, 0x25, 0x66 };

static mutex_t lock = LWP_MUTEX_NULL;
static int users;
// MEM2_PROT as it was before the first unlock: put back with the check. Left
// at 2 (the PPC may write IOS's memory), it outlived HBC until IOS reloaded,
// and on the bench Wii HBC 1.10.22 with its avatar then hung 20 to 50 s into
// the next run (twice, right after Save Wii Menu art; never after a power cycle).
static u16 mem2_prot;

bool nand_ahbprot(void) {
	return read32(0x0d800064) == 0xffffffff;
}

// Where the unlock patched: the relock goes there instead of scanning MEM2
// again. More sites than this are left as they are.
#define SITES 8
static u8 *site[SITES];
static int sites;

static bool check_at(const u8 *p, u8 branch) {
	return p[0] == perm_check[0] && p[1] == perm_check[1] && p[2] == branch &&
		   !memcmp(p + 3, perm_check + 3, sizeof(perm_check) - 3);
}

static void set_branch(u8 *p, u8 branch) {
	p[2] = branch;
	DCFlushRange((void *) ((u32) p & ~31), 64);
	ICInvalidateRange((void *) ((u32) p & ~31), 64);
}

// Returns how many sites changed.
static int patch(bool lifted) {
	u32 *w = (u32 *) (*(u32 *) 0x80003134 & ~3), *end = (u32 *) 0x94000000;
	int k, n = 0;

	if (!nand_ahbprot() || (u32) w < 0x93000000 || (u32) w >= 0x94000000)
		return 0;
	if (lifted)
		mem2_prot = read16(MEM2_PROT);
	write16(MEM2_PROT, 2);
	if (lifted) {
		// A word at a time: Thumb code starts on a halfword, so the check
		// starts in either half of one.
		sites = 0;
		for (; w < end - 2 && sites < SITES; ++w) {
			if (*w >> 16 != 0x428B && (*w & 0xFFFF) != 0x428B)
				continue;
			for (k = 0; k < 4; k += 2) {
				u8 *p = (u8 *) w + k;
				if (check_at(p, 0xD0) && sites < SITES) {
					set_branch(p, 0xE0);
					site[sites++] = p;
				}
			}
		}
		n = sites;
	} else {
		for (k = 0; k < sites; ++k) {
			if (check_at(site[k], 0xE0)) {
				set_branch(site[k], 0xD0);
				++n;
			}
		}
		sites = 0;
	}
	// Put back with the check, or now if the unlock found nothing to patch
	// (no nand_relock follows a failed nand_unlock).
	if (!lifted || !n)
		write16(MEM2_PROT, mem2_prot);
	return n;
}

int nand_unlock(void) {
	int n;
	u32 level;

	_CPU_ISR_Disable(level);
	if (lock == LWP_MUTEX_NULL)
		LWP_MutexInit(&lock, false);
	_CPU_ISR_Restore(level);
	LWP_MutexLock(lock);
	n = users > 0 ? sites : patch(true);
	if (n > 0)
		++users;
	LWP_MutexUnlock(lock);
	return n;
}

int nand_relock(void) {
	int n = 0;

	LWP_MutexLock(lock);
	if (users > 0 && --users == 0)
		n = patch(false);
	LWP_MutexUnlock(lock);
	return n;
}
