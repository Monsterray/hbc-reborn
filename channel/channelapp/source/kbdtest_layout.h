// Where kbdtest.c puts the Wii Menu's keyboard panes that the files lay out
// for another region or off the picture. Plain lytgx calls, so a PC test can
// run the same placements (tests/host/test_lytgx.py).

#ifndef KBDTEST_LAYOUT_H
#define KBDTEST_LAYOUT_H

#include "../../../sdk/lytgx/lytgx.h"

// The candidate strip: slots side by side in the Wii's text area (390 units).
#define KBDL_SLOTS 4
#define KBDL_AREA_LEFT -477.0f    // the area's left edge in W_predictWindow's frame
#define KBDL_AREA_W 390.0f
#define KBDL_GAP 14.0f            // between two words: a space

// The phone pad's tabs (abc, ABC, 123, Aa): the Wii draws them for Japanese
// off the left edge, so they are brought inside the picture, left of the keys,
// each the height of the key row beside it with the rows' own spacing.
void kbdl_phone(lg_layout *cp);

// The candidate words in their slots.
void kbdl_strip(lg_layout *prd);

// The toolbar's Cancel plate: the file stores its focus pose (scale 1.12);
// fs_VK_toolbar_a_normal holds the rest value, 1.
void kbdl_toolbar(lg_layout *bar);

#endif
