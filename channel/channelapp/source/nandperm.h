#ifndef _NANDPERM_H_
#define _NANDPERM_H_

#include <gctypes.h>

// IOS's NAND permission check, lifted only around HBC's own reads and writes
// of the Wii Menu's files (the Message Board's play log, the Mii faces).
// Needs AHBPROT (HBC's IOS has it). Calls nest: the check comes back when
// the last nand_unlock() is matched by nand_relock().

bool nand_ahbprot(void);

// The number of patched sites while the check is lifted (now or already);
// 0 without AHBPROT or the patch site. Match every nonzero with nand_relock().
int nand_unlock(void);
// The number of sites put back: 0 while another nand_unlock() still holds it.
int nand_relock(void);

#endif
