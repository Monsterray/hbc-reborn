/*
 * ku_bg.c - kbdui's background (fs_VK_bg_a): the Wii's striped white
 * stretched over the whole window. No logic of its own. Public domain.
 */

#include <string.h>

#include "ku_int.h"

static int draw(kbdui *ui, int part, ku_op *ops, int max) {
	(void) ui;
	if (max < 1)
		return 0;
	memset(ops, 0, sizeof(*ops));
	ops->op = KU_OP_FILL;
	ops->part = part;
	ops->pane = "BC_white";   // the layout's one picture
	return 1;
}

const ku_part ku_part_bg = {
	.name = "bg",
	.layout = "fs_VK_bg_a",
	.draw = draw,
};
