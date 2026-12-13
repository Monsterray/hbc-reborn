// Leaving an app for the System Menu, the Priiloader menu, a restart or a
// power-off, so that it works on a Wii with Priiloader. One implementation
// for HBC (channel/channelapp/source/main.c) and the agent's HOME overlay
// (overlay.c); an app can call it too (hbc_leave()).
//
// Why a plain SYS_ResetSystem(SYS_RETURNTOMENU) is not enough
// -----------------------------------------------------------
// libogc's SYS_RETURNTOMENU is WII_ReturnToMenu(): state.dat gets type
// "return" (3), returnto "menu", and ES launches the System Menu (1-2). With
// Priiloader installed, 1-2's boot content is Priiloader. It reads state.dat
// and applies its "Return to" setting (priiloader-reborn
// src/priiloader/source/main.cpp, "case TYPE_RETURN"): System Menu,
// Priiloader's menu, Autoboot or a file. On a Wii whose Return to is Autoboot
// (the bench Wiis: Autoboot is HBC), "Exit to System Menu" lands in HBC
// again, a loop that looks like a button that does nothing.
//
// Priiloader's "magic word": a 32-bit value it looks for, before it reads its
// settings, at 0x8132fffb and at 0x817feff0 in MEM1 (CheckMagicWords(), both
// addresses are checked, the first found counts). It survives the ES launch
// of the System Menu. Priiloader clears it after reading it.
//
//   "Daco" 0x4461636f  stay in Priiloader's menu: no autoboot, no return-to
//   "Pune" 0x50756e65  boot the System Menu, whatever the settings say
//   "Abra" 0x41627261  run the autoboot setting
//
// USB Loader GX writes "Pune" before SYS_ResetSystem(SYS_RETURNTOMENU) in
// Sys_LoadMenu() and "Daco" in Sys_LoadPriiloader() (source/sys.cpp); the
// word is harmless where Priiloader is not installed.
//
// hbc_leave() therefore writes the word the destination needs. For a restart
// or a power-off it clears both addresses instead, so a word left by an
// earlier attempt cannot steer the next boot (a hot reset keeps MEM1).

#ifndef HBC_SYSMENU_H
#define HBC_SYSMENU_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	HBC_PRII_WORD_NONE = 0,
	HBC_PRII_WORD_MENU = 0x4461636f,     // "Daco"
	HBC_PRII_WORD_SYSMENU = 0x50756e65,  // "Pune"
	HBC_PRII_WORD_AUTOBOOT = 0x41627261  // "Abra"
} hbc_priiloader_word;

#define HBC_PRII_ADDR_1 0x8132fffbu
#define HBC_PRII_ADDR_2 0x817feff0u

typedef enum {
	HBC_LEAVE_SYSTEM_MENU,       // the Wii Menu, skipping Priiloader's autoboot
	HBC_LEAVE_PRIILOADER_MENU,   // Priiloader's own menu (the System Menu on a Wii without it)
	HBC_LEAVE_RESTART,           // a hot reset: BootMii, then Priiloader's autoboot as usual
	HBC_LEAVE_POWER_OFF          // libogc's SYS_POWEROFF: the Wii switches off
} hbc_leave_to;

// The word hbc_leave() leaves for a destination (HBC_PRII_WORD_NONE: none).
hbc_priiloader_word hbc_leave_word(hbc_leave_to to);

// Stores the word (big endian, unaligned as Priiloader reads it) at both
// addresses of the MEM1 image that starts at `mem1`, the cached address
// 0x80000000 on a Wii. HBC_PRII_WORD_NONE clears them. No cache flush: the
// caller does that (hbc_leave() does).
void hbc_priiloader_word_store(unsigned char *mem1, hbc_priiloader_word word);

// Sets the word for `to`, flushes it to memory and resets through libogc.
// If that returns (the reset failed), it resets as the agent's way out
// does: STM's hot reset, then HW_RESETS with AHBPROT open (not on a vWii);
// it returns only when neither reset the Wii. The caller has closed its
// files, threads and video. Wii builds only.
void hbc_leave(hbc_leave_to to);

#ifdef __cplusplus
}
#endif

#endif
