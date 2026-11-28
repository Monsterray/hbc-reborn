/*
 * ku_place.h - where kbdui puts the Wii Menu's keyboard panes that the files
 * lay out for another region or off the picture. Plain lytgx tree calls,
 * made once when a layout opens, so a PC test runs the same placements
 * (tests/host/test_lytgx.py, test_kbdui.py). Public domain.
 */

#ifndef KU_PLACE_H
#define KU_PLACE_H

#include "../lytgx/lytgx.h"

/* The candidate strip (fs_VK_predictInput_a): the Wii's text area
 * N_prdcTextArea is 390 units wide from x -477 in W_predictWindow's frame.
 * The words stand side by side in it; KU_STRIP_SLOTS is how many fit a page
 * when each is a slot (the arrows' step), KU_STRIP_GAP the space between
 * two words (a space of the system font at the strip's size, about 14). */
#define KU_STRIP_SLOTS 4
#define KU_STRIP_LEFT -477.0f
#define KU_STRIP_W 390.0f
#define KU_STRIP_GAP 14.0f
#define KU_STRIP_WORDS 20          /* T_prdc_Text_00..19: the file's ring of words */
#define KU_STRIP_SLOT_PAD 6.0f     /* a slot's text box is this much narrower than its pitch */

/* The phone pad's tabs (fs_VK_cellPhone_a, Abc/abc/ABC/123): the file has
 * them for Japanese off the left edge (N_KeyChange_all at x -239, the tabs at
 * x -330, the hit panes at -351). They come inside the picture, left of the
 * keys, each the height of the key row beside it with the rows' spacing:
 * the keys are 116 x 54 at rows 38, -15, -68 and -121 (53 apart, y up), from
 * x -167, so a tab 136 wide that ends at the keys is centred 4 right of
 * N_KeyChange_all. The hit panes B_ChngTag_* go with them. The x holds only
 * until the tabs' rest poses settle, since those files animate it: _normal
 * puts a tab at x -20, _toggle-ON the lit one at -8, 12 nearer the keys (as
 * on lrwii, 2026-11-27); the y and the size stay. */
#define KU_TABS 4
#define KU_TAB_X 4.0f
#define KU_TAB_Y0 38.0f
#define KU_TAB_PITCH 53.0f
#define KU_TAB_W 136.0f
#define KU_TAB_H 54.0f

void ku_place_phone(lg_layout *cp);

/* The candidate words in their slots. */
void ku_place_strip(lg_layout *prd);

/* The toolbar's Cancel plate: the file stores its focus pose (scale 1.12);
 * fs_VK_toolbar_a_normal holds the rest value, 1. */
void ku_place_toolbar(lg_layout *bar);

#endif
