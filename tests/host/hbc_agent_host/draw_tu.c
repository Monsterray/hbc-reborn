/* sdk/hbc_agent/ov_draw.c on the PC, counting what the overlay's frames cost
 * for overlay_tu.c's test_cost: the bytes ov_dim_copy writes, and the floorf
 * calls of ov_sprite_at (ov_draw.c's only ones: two for each pixel it visits
 * around a pointer). */

#include <math.h>
#include <stdint.h>

unsigned long draw_floorf_calls, draw_dim_bytes;

#define floorf(x) (draw_floorf_calls++, floorf(x))
#define ov_dim_copy ov_dim_copy_counted
#include "../../../sdk/hbc_agent/ov_draw.c"
#undef ov_dim_copy
#undef floorf

void ov_dim_copy(ov_canvas *dst, const uint8_t *src, int level);

void ov_dim_copy(ov_canvas *dst, const uint8_t *src, int level) {
	draw_dim_bytes += (unsigned long) dst->h * dst->stride;
	ov_dim_copy_counted(dst, src, level);
}
