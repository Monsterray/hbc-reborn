// channel/channelapp/source/netreload.c's decisions on a PC
// (tests/host/test_netreload.py). Exits 0 when every check holds.

#include <assert.h>
#include <string.h>
#include "netreload.h"

// HBC's life with a network that never starts: reads the note, fails, reloads
// when told to. Returns the number of reloads in the given number of starts.
static int life(netreload_trouble t, int starts, u32 *clock)
{
	netreload_note note;
	int i, reloads = 0;

	memset(&note, 0xa5, sizeof(note));   // a cold boot's memory
	for (i = 0; i < starts; i++) {
		*clock += 3600;
		if (netreload_due(&t, &note, *clock)) {
			netreload_fill(&note, *clock, 0);
			reloads++;
		}
	}
	return reloads;
}

int main(void)
{
	netreload_trouble none = { 0, false, false }, one = { 1, false, false },
		two = { 2, false, false }, many = { 50, false, false }, hang = { 0, true, false },
		no_config = { 50, true, true };
	netreload_note note;
	static u8 cfg[0x1b5c];
	u32 clock = 1000;

	memset(&note, 0, sizeof(note));
	assert(!netreload_valid(&note));
	memset(&note, 0xff, sizeof(note));
	assert(!netreload_valid(&note));

	// Two failed starts, or one hang.
	assert(!netreload_due(&none, &note, 1000));
	assert(!netreload_due(&one, &note, 1000));
	assert(netreload_due(&two, &note, 1000));
	assert(netreload_due(&hang, &note, 1000));
	assert(!netreload_due(&no_config, &note, 1000));

	// A Wii whose network never works: once, however often HBC starts.
	assert(life(many, 100, &clock) == 1);
	assert(life(hang, 100, &clock) == 1);
	assert(life(no_config, 100, &clock) == 0);
	assert(life(one, 100, &clock) == 0);

	// The network came up after the reload: another one may come, but not soon.
	netreload_fill(&note, 5000, 0);
	assert(netreload_valid(&note) && note.at == 5000 && !note.up);
	assert(!netreload_due(&two, &note, 5000 + 100 * NETRELOAD_AGAIN_S));
	netreload_fill(&note, note.at, 1);
	assert(netreload_valid(&note));
	assert(!netreload_due(&hang, &note, 5000 + NETRELOAD_AGAIN_S - 1));
	assert(netreload_due(&hang, &note, 5000 + NETRELOAD_AGAIN_S));
	assert(netreload_due(&two, &note, 4000));   // a clock set back

	// The network coming up is noted once, whatever the menu does, and at once:
	// a bench job launches its app seconds after the reload.
	memset(&note, 0xa5, sizeof(note));
	assert(!netreload_came_up(&note, 1));   // no reload to note it for
	netreload_fill(&note, 5000, 0);
	assert(!netreload_came_up(&note, 0) && !note.up);
	assert(netreload_came_up(&note, 1));
	assert(netreload_valid(&note) && note.up && note.at == 5000);
	assert(!netreload_came_up(&note, 1));
	assert(!netreload_due(&hang, &note, 5000 + NETRELOAD_AGAIN_S - 1));
	assert(netreload_due(&hang, &note, 5000 + NETRELOAD_AGAIN_S));

	// 10 s without a button, on a clock that wraps on the way.
	{
		u32 t = 0u - 5000;
		netreload_idle idle = { t, t };

		for (int i = 0; i < 9990; i += 10)
			assert(!netreload_frame(&idle, t += 10));
		assert(netreload_frame(&idle, t += 10));
		idle.input_at = t;                       // a button
		for (int i = 0; i < 9990; i += 10)
			assert(!netreload_frame(&idle, t += 10));
		assert(netreload_frame(&idle, t += 10));
		// The HOME menu was open for a minute: its closing is use as well.
		t += 60000;
		for (int i = 0; i < 10000; i += 10)
			assert(!netreload_frame(&idle, t + i));
		assert(netreload_frame(&idle, t + 10000));
	}

	// Any bit wrong and it is no note.
	for (int i = 0; i < 128; i++) {
		netreload_note bad = note;

		((u32 *) &bad)[i / 32] ^= 1u << i % 32;
		assert(!netreload_valid(&bad));
	}

	// config.dat: 0x80 in one of the three connections' flags.
	assert(netreload_none_selected(cfg, sizeof(cfg)));
	assert(!netreload_none_selected(cfg, 8 + 3 * 0x91c - 1));   // too short to say
	assert(!netreload_none_selected(cfg, -106));
	for (int i = 0; i < 3; i++) {
		memset(cfg, 0x7f, sizeof(cfg));
		assert(netreload_none_selected(cfg, sizeof(cfg)));
		cfg[8 + i * 0x91c] = 0x87;
		assert(!netreload_none_selected(cfg, sizeof(cfg)));
	}
	return 0;
}
