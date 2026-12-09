// Leaving an app for the System Menu with Priiloader on the Wii: see
// sysmenu.h. The pure part builds on a PC with -DSYSMENU_HOST
// (tests/host/test_sysmenu.py).

#include "sysmenu.h"

hbc_priiloader_word hbc_leave_word(hbc_leave_to to) {
	switch (to) {
	case HBC_LEAVE_SYSTEM_MENU:
		return HBC_PRII_WORD_SYSMENU;
	case HBC_LEAVE_PRIILOADER_MENU:
		return HBC_PRII_WORD_MENU;
	default:
		return HBC_PRII_WORD_NONE;
	}
}

static void store32(unsigned char *p, unsigned v) {
	p[0] = (unsigned char) (v >> 24);
	p[1] = (unsigned char) (v >> 16);
	p[2] = (unsigned char) (v >> 8);
	p[3] = (unsigned char) v;
}

void hbc_priiloader_word_store(unsigned char *mem1, hbc_priiloader_word word) {
	store32(mem1 + (HBC_PRII_ADDR_1 - 0x80000000u), (unsigned) word);
	store32(mem1 + (HBC_PRII_ADDR_2 - 0x80000000u), (unsigned) word);
}

#ifndef SYSMENU_HOST
#include <ogcsys.h>
#include <ogc/cache.h>

#include "agent_int.h"

void hbc_leave(hbc_leave_to to) {
	hbc_priiloader_word_store((unsigned char *) 0x80000000, hbc_leave_word(to));
	DCFlushRange((void *) HBC_PRII_ADDR_1, 4);
	DCFlushRange((void *) HBC_PRII_ADDR_2, 4);

	SYS_ResetSystem(to == HBC_LEAVE_RESTART ? SYS_RESTART :
					to == HBC_LEAVE_POWER_OFF ? SYS_POWEROFF : SYS_RETURNTOMENU, 0, 0);
	// Still here: libogc's reset failed, with IOS and interrupts already
	// shut down. The Wii Menu resets through STM then (__OSHotReset).
	agent_reset_only();
}
#endif
