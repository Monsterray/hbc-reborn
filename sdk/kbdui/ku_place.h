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
 * when each is a slot (the arrows' step). Between two words the Menu leaves
 * a margin in the area's frame, 20 at 4:3 and 10 at 16:9
 * (textinput::UITextArea's margin, by the screen's width). */
#define KU_STRIP_SLOTS 4
#define KU_STRIP_LEFT -477.0f
#define KU_STRIP_W 390.0f
#define KU_STRIP_MARGIN_4X3 20.0f
#define KU_STRIP_MARGIN_16X9 10.0f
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

/* The candidate words in their slots, clipped as the Menu draws them
 * (UITextArea::Draw, tiCandidateBox.cpp:1153-1192): N_prdc_Texts inside the
 * text area N_prdcTextArea across, and a word drawn on top (the pointed one,
 * lg_draw_last) inside only the area's right edge: it grows over the window
 * to the left, never under the arrows. */
void ku_place_strip(lg_layout *prd);

/* The toolbar's Cancel plate: the file stores its focus pose (scale 1.12);
 * fs_VK_toolbar_a_normal holds the rest value, 1. */
void ku_place_toolbar(lg_layout *bar);

/* The number box (fs_VK_textBox_b) needs no placing: at 16:9 it is narrower
 * than the file by the widescreen rule (lytgx's lg_set_aspect), since its
 * frames, bars and text are location adjusted and the keys under it are not.
 * That is what the recording of 2026-11-27 shows (16:9, the picture 1829 px
 * wide for the plane's 608 units, 3.008 px a unit), against 608 / 832 =
 * 0.731:
 *   the frame W_TextBox_00   1104 px, the file's 504 units:    0.728
 *   the separator bars       259 px apart, the file's 117.5:   0.733
 *   a digit's advance        64 px, the file's 29.4 (47/32 x 20): 0.724 */

#endif
