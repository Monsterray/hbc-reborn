// channel/channelapp/source/netinit.c's network wait on a PC, against a busy
// or failed IOS, with a fake clock that usleep advances
// (tests/host/test_netinit.py). Exits 0 when every check holds.

#include <assert.h>
#include <errno.h>
#include <unistd.h>
#include "netinit.h"

u64 now;
static volatile bool stop, restart;
static int polls, sleeps, mode;

s32 net_get_status(void)
{
	polls++;
	if (mode == 1 && now >= 12100)
		return 0;
	if (mode == 2)
		return -EIO;
	return -EBUSY;
}

int usleep(useconds_t us)
{
	now += us / 1000;
	sleeps++;
	if (mode == 3 && now >= 150)
		restart = true;
	if (mode == 4 && now >= 150)
		stop = true;
	return 0;
}

static void reset(int m)
{
	now = 0;
	stop = restart = false;
	polls = sleeps = 0;
	mode = m;
}

int main(void)
{
	// A perpetually busy IOS cannot keep HBC polling forever.
	reset(0);
	assert(netinit_wait(0, &stop, &restart) == -ETIMEDOUT);
	assert(now == HBC_NET_INIT_TIMEOUT_MS);
	assert(sleeps == 600 && polls == 600);
	// The observed 12.1-second successful connection remains allowed.
	reset(1);
	assert(netinit_wait(0, &stop, &restart) == 0);
	assert(now == 12100);
	reset(2);
	assert(netinit_wait(0, &stop, &restart) == -EIO);
	assert(!sleeps);
	// Restart/exit interrupt an already-busy wait at the next poll.
	reset(3);
	assert(netinit_wait(0, &stop, &restart) == -ECANCELED);
	assert(now == 150 && restart && !stop);
	reset(4);
	assert(netinit_wait(0, &stop, &restart) == -ECANCELED);
	assert(now == 150 && stop && !restart);
	// Pending cancellation wins even before querying IOS.
	reset(0);
	restart = true;
	assert(netinit_wait(0, &stop, &restart) == -ECANCELED);
	assert(!polls && !sleeps);
	// Retry attempts share the original deadline, rather than extending it.
	reset(0);
	now = 29950;
	assert(netinit_wait(0, &stop, &restart) == -ETIMEDOUT);
	assert(now == 30000 && sleeps == 1);
	return 0;
}
