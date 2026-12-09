/* The Mii Channel's body animations as the host harnesses build a body by
 * hand (no file): their names, lengths in frames and loop flags. One table
 * for miidraw_host --anim and avatar_host; sdk/mii's cue table goes by the
 * names, and tests/lib/mii_cues.py reads this table. */
#ifndef CHANNEL_ANIMS_H
#define CHANNEL_ANIMS_H

#include <string.h>

#include "miidraw.h"

/* b emptied, then these animations and nothing else. */
static void channel_anims(mii_body *b) {
	static const struct {
		const char *name;
		int frames, loop;
	} anims[] = {
		{ "bodyWait", 120, 1 }, { "bodyWalk", 40, 1 }, { "bodyRun", 40, 1 }, { "bodyGreeting", 96, 0 },
		{ "bodyTalk", 100, 1 }, { "bodyTalk_01", 150, 1 }, { "bodyCatnap_00", 120, 1 },
		{ "bodyCatnap_01", 90, 0 }, { "bodySlap_00", 150, 0 }, { "bodySlap_03", 180, 0 },
		{ "bodyGetDown", 60, 0 }, { "bodySlip_00", 60, 0 }, { "bodySlip_01", 60, 0 },
		{ "bodysnart_00", 40, 0 }, { "bodysnart_01", 40, 0 }, { "bodyWallow", 80, 1 },
	};
	int i;

	memset(b, 0, sizeof(*b));
	b->nanims = (int) (sizeof(anims) / sizeof(anims[0]));
	for (i = 0; i < b->nanims; ++i) {
		strcpy(b->anim[i].name, anims[i].name);
		b->anim[i].frames = anims[i].frames;
		b->anim[i].loop = anims[i].loop;
	}
}

#endif
