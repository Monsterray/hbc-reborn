/* The Wii's MEM1 and MEM2 on the PC, at the addresses the agent uses:
 * cached 0x80000000 and 0x90000000, uncached 0xc0000000 and 0xd0000000, the
 * two views of each one memory (ogc_host.h, wii_mem_map()). */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#include <windows.h>

static bool map(uintptr_t cached, uintptr_t uncached, size_t size) {
	HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, (DWORD) size, NULL);

	return h && MapViewOfFileEx(h, FILE_MAP_ALL_ACCESS, 0, 0, size, (void *) cached) == (void *) cached &&
		   MapViewOfFileEx(h, FILE_MAP_ALL_ACCESS, 0, 0, size, (void *) uncached) == (void *) uncached;
}
#else
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>

static bool view(int fd, uintptr_t at, size_t size) {
	void *p = mmap((void *) at, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

	if (p == (void *) at)
		return true;
	if (p != MAP_FAILED)
		munmap(p, size);   // somewhere else: the address was taken
	return false;
}

static bool map(uintptr_t cached, uintptr_t uncached, size_t size) {
	FILE *f = tmpfile();

	return f && ftruncate(fileno(f), (off_t) size) == 0 && view(fileno(f), cached, size) &&
		   view(fileno(f), uncached, size);
}
#endif

bool wii_mem_map(void) {
	static int done = -1;

	if (done < 0)
		done = map(0x80000000u, 0xc0000000u, 24u << 20) &&
			   map(0x90000000u, 0xd0000000u, 64u << 20);
	return done;
}
