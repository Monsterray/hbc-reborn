// channel/channelapp/source/netinit.c's network wait on a PC, against a slow
// or failed start, with a fake clock that usleep advances
// (tests/host/test_netinit.py). Exits 0 when every check holds. The start
// itself, and its time limits, are sdk/netjoin's (tests/host/test_netjoin.py).

#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <unistd.h>
#include <gctypes.h>

#define NETJOIN_H
static s32 netjoin_status(void);
#include "netinit.c"

static u64 now;
static volatile bool stop, restart;
static int polls, sleeps, mode;

static s32 netjoin_status(void)
{
	polls++;
	if (mode == 1 && now >= 24000)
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
	// lrwii's slowest join, 24 s: polled every 50 ms until it is there.
	reset(1);
	assert(netinit_wait(&stop, &restart) == 0);
	assert(now == 24000 && sleeps == 480 && polls == 481);
	reset(2);
	assert(netinit_wait(&stop, &restart) == -EIO);
	assert(!sleeps);
	// Restart/exit interrupt a busy wait at the next poll.
	reset(3);
	assert(netinit_wait(&stop, &restart) == -ECANCELED);
	assert(now == 150 && restart && !stop);
	reset(4);
	assert(netinit_wait(&stop, &restart) == -ECANCELED);
	assert(now == 150 && stop && !restart);
	// Pending cancellation wins even before asking.
	reset(1);
	restart = true;
	assert(netinit_wait(&stop, &restart) == -ECANCELED);
	assert(!polls && !sleeps);
	return 0;
}
