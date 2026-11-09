// Read-only probe for the signature-check sites in IOS's MEM2 (the patterns
// channel/channelapp/source/sigscan.c looks for). It writes nothing to IOS's
// memory. The one write is to the MEM2_PROT hardware register (0x0D8B420A),
// set to 2 for the second and third scans and put back, the same step
// nandperm.c and tests/apps/nandget --unlock take before reading or patching IOS.
//
// Each scan covers 0x90000000-0x94000000 in 64 KB pieces, at every byte
// offset, and counts:
//   exact7    20 07 23 A2   and   20 07 4B 0B  (what sigscan.c wants), split
//             into even and odd addresses
//   variant   20 xx 23 A2   and   20 xx 4B 0B  (any xx, any alignment)
// with the first hits printed with their address and 8 bytes, then the 64
// bytes around each (32 before, 32 from the hit), read from the same mirror:
// nandperm.c's table of known IOS builds pins a site by those bytes.
// Scan A: MEM2_PROT as found, read through the uncached mirror (0xD...).
// Scan B: MEM2_PROT = 2, uncached.  Scan C: MEM2_PROT = 2, cached (0x9...),
// the way nandperm.c reads.  Report: sd:/sigscan_probe/report.txt.

#include <gccore.h>
#include <fat.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern void __exception_setreload(int t);

#define MEM2_PROT 0x0D8B420A
#define LO 0x10000000u	/* physical */
#define HI 0x14000000u
#define PIECE 0x10000u
#define MAXHITS 12

static FILE *report;
static u8 buf[PIECE + 8] ATTRIBUTE_ALIGN(32);

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
	char t[512];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(t, sizeof t, fmt, ap);
	va_end(ap);
	printf("%s", t);
	if (report) {
		fputs(t, report);
		fflush(report);
	}
}

// The 64 bytes from 32 before the hit, read straight from memory.
static void context(u32 phys, bool cached)
{
	const u8 *q = (const u8 *)((cached ? 0x80000000u : 0xC0000000u) + phys - 32);
	int row, j;

	if (phys < LO + 32 || phys + 32 > HI)
		return;
	for (row = 0; row < 4; ++row) {
		char line[80], *o = line;

		for (j = 0; j < 16; ++j)
			o += sprintf(o, "%02x%s", q[row * 16 + j], j == 15 ? "" : " ");
		say("    %+3d: %s\n", row * 16 - 32, line);
	}
}

static void scan(const char *name, bool cached)
{
	u32 heap = *(u32 *)0x80003134;
	u32 a, i;
	u32 exact_even[2] = { 0, 0 }, exact_odd[2] = { 0, 0 }, variant[2] = { 0, 0 };
	u32 nonzero = 0, hits = 0;
	u64 t0 = gettime();

	say("SCAN %s: %s mirror, range 0x%08x-0x%08x, heap start 0x%08x, MEM2_PROT 0x%04x\n", name,
	    cached ? "cached" : "uncached", 0x90000000u, 0x94000000u, (unsigned)heap,
	    (unsigned)read16(MEM2_PROT));
	for (a = LO; a < HI; a += PIECE) {
		const u8 *src = (const u8 *)((cached ? 0x80000000u : 0xC0000000u) + a);

		memset(buf + PIECE, 0, 8);
		memcpy(buf, src, a + PIECE == HI ? PIECE : PIECE + 4);
		for (i = 0; i < PIECE; i += 4)
			if (*(u32 *)(buf + i))
				nonzero++;
		for (i = 0; i < PIECE; ++i) {
			int k;

			if (buf[i] != 0x20)
				continue;
			for (k = 0; k < 2; ++k) {
				u8 c = k ? 0x4B : 0x23, d = k ? 0x0B : 0xA2;
				bool v = buf[i + 2] == c && buf[i + 3] == d;
				bool e = v && buf[i + 1] == 0x07;

				if (!v)
					continue;
				variant[k]++;
				if (e)
					(((a + i) & 1) ? exact_odd : exact_even)[k]++;
				if (hits++ < MAXHITS) {
					const u8 *q = buf + i;

					say("  hit %s at 0x%08x (%s): %02x %02x %02x %02x %02x %02x %02x %02x%s\n",
					    k ? "20 xx 4B 0B" : "20 xx 23 A2", 0x80000000u + a + i,
					    (u32)(0x80000000u + a + i) < heap ? "below heap start" : "above heap start",
					    q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7], e ? "  EXACT" : "");
					context(a + i, cached);
				}
			}
		}
	}
	say("  nonzero words %u of %u\n", (unsigned)nonzero, (unsigned)((HI - LO) / 4));
	say("  20 07 23 A2: even %u odd %u, any xx %u\n", (unsigned)exact_even[0], (unsigned)exact_odd[0],
	    (unsigned)variant[0]);
	say("  20 07 4B 0B: even %u odd %u, any xx %u\n", (unsigned)exact_even[1], (unsigned)exact_odd[1],
	    (unsigned)variant[1]);
	say("  took %u ms\n", (unsigned)ticks_to_millisecs(gettime() - t0));
}

int main(void)
{
	void *xfb;
	GXRModeObj *rmode;
	u16 prot;
	int i;

	__exception_setreload(5);
	VIDEO_Init();
	rmode = VIDEO_GetPreferredMode(NULL);
	xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight, rmode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_Configure(rmode);
	VIDEO_SetNextFramebuffer(xfb);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();

	if (fatInitDefault()) {
		mkdir("sd:/sigscan_probe", 0777);
		report = fopen("sd:/sigscan_probe/report.txt", "w");
	}
	say("sigscan_probe (read-only): IOS %d v%d, AHBPROT %s, 0x80003130 = 0x%08x, 0x80003134 = 0x%08x\n",
	    IOS_GetVersion(), IOS_GetRevision(), read32(0x0d800064) == 0xffffffff ? "open" : "closed",
	    (unsigned)*(u32 *)0x80003130, (unsigned)*(u32 *)0x80003134);
	prot = read16(MEM2_PROT);
	say("MEM2_PROT at start 0x%04x\n", prot);
	if (read32(0x0d800064) == 0xffffffff) {
		scan("A", false);
		write16(MEM2_PROT, 2);
		say("MEM2_PROT now 0x%04x\n", (unsigned)read16(MEM2_PROT));
		scan("B", false);
		scan("C", true);
		write16(MEM2_PROT, prot);
		say("MEM2_PROT put back to 0x%04x\n", (unsigned)read16(MEM2_PROT));
	} else {
		say("AHBPROT closed: nothing scanned\n");
	}
	say("done\n");
	if (report) {
		fclose(report);
		fatUnmount("sd:");
	}
	for (i = 0; i < 60 * 15; ++i)
		VIDEO_WaitVSync();
	return 0;
}
