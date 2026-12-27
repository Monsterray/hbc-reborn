#include "netreload.h"

#define NOTE_MAGIC 0x4842524cu   // "HBRL"

bool netreload_frame(netreload_idle *i, u32 now_ms) {
	if (now_ms - i->frame_at >= NETRELOAD_NESTED_MS)
		i->input_at = now_ms;
	i->frame_at = now_ms;
	return now_ms - i->input_at >= NETRELOAD_IDLE_S * 1000;
}

bool netreload_valid(const netreload_note *n) {
	return n->magic == NOTE_MAGIC && n->up <= 1 && n->check == (n->magic ^ n->at ^ ~n->up);
}

void netreload_fill(netreload_note *n, u32 at, u32 up) {
	n->magic = NOTE_MAGIC;
	n->at = at;
	n->up = up;
	n->check = n->magic ^ at ^ ~up;
}

bool netreload_came_up(netreload_note *n, u32 net_starts) {
	if (!net_starts || !netreload_valid(n) || n->up)
		return false;
	netreload_fill(n, n->at, 1);
	return true;
}

bool netreload_due(const netreload_trouble *t, const netreload_note *note, u32 now) {
	if (t->no_config || (!t->hung && t->fails < NETRELOAD_FAILS))
		return false;
	// Reloaded before, and the network has not worked since: a reload does not
	// help this Wii. A clock set back counts as long ago (the difference wraps).
	return !netreload_valid(note) || (note->up && now - note->at >= NETRELOAD_AGAIN_S);
}

bool netreload_none_selected(const u8 *cfg, s32 len) {
	int i;

	if (len < 8 + 3 * 0x91c)
		return false;
	// Three connections of 0x91c bytes after 8; flag 0x80 is the one in use.
	for (i = 0; i < 3; ++i)
		if (cfg[8 + i * 0x91c] & 0x80)
			return false;
	return true;
}
