#ifndef HBC_NETRELOAD_H
#define HBC_NETRELOAD_H

#include <gctypes.h>
#include <stdbool.h>

// When HBC starts itself again for a network that does not come up. A failed
// start is not cured by another one in the same IOS; a fresh HBC start cures it
// (27 of 27 drop-offs in the bench's logs). So after two failed starts in a row,
// or one that IOS never answered, HBC reloads once. No Wii calls here:
// tests/host/test_netreload.py runs it on a PC.

// Starts that must fail in a row.
#define NETRELOAD_FAILS 2
// Once the network has come up again, the next reload waits this long after the
// last: a network that comes up and hangs again must not restart HBC for ever.
#define NETRELOAD_AGAIN_S (10 * 60)
// And no button for this long: nobody is using the menu.
#define NETRELOAD_IDLE_S 10
// A frame of the menu this long was something with a loop of its own, such as
// the HOME menu or a question: it ate the buttons pressed meanwhile.
#define NETRELOAD_NESTED_MS 1000

// The note of the last reload, kept where a title launch leaves it alone: MEM2,
// between the crash block's end and the kept log (sdk/hbc_agent/hbc_agent.h).
// HBC reads it as it starts; a cold boot's garbage fails the check word.
#define NETRELOAD_ADDR 0x918000f0

typedef struct {
	u32 magic;
	u32 at;      // the Wii's clock at the reload, in seconds
	u32 up;      // the network has come up since
	u32 check;
} netreload_note;

typedef struct {
	u32 fails;       // failed starts in a row
	bool hung;       // IOS never answered a start or a cleanup
	bool no_config;  // no connection is set up: nothing a reload could cure
} netreload_trouble;

// How long nobody has used the menu, on a clock in ms that may wrap.
typedef struct {
	u32 frame_at, input_at;
} netreload_idle;

// At the start of each frame of the menu; true when it has been idle long
// enough. For a button, set input_at too.
bool netreload_frame(netreload_idle *i, u32 now_ms);

bool netreload_valid(const netreload_note *n);
void netreload_fill(netreload_note *n, u32 at, u32 up);
// The network has come up (net_starts: how often since HBC started): true when
// the note did not say so yet and now does, so that it must be written.
bool netreload_came_up(netreload_note *n, u32 net_starts);
// Whether to reload now. note: the last reload's, valid or not.
bool netreload_due(const netreload_trouble *t, const netreload_note *note, u32 now);
// The Wii Menu's connection settings (/shared2/sys/net/02/config.dat) with none
// of the three connections in use. False when len is too short to say.
bool netreload_none_selected(const u8 *cfg, s32 len);

#endif
