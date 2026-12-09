// channel/channelapp/source/netrecovery.c's cleanup supervision on a PC,
// independent of the wedged worker mutex, with a clock the harness sets
// (tests/host/test_netrecovery.py). Exits 0 when every check holds.

#include <assert.h>
#include <stdint.h>
#include "netrecovery.h"

uint64_t now;

int main(void)
{
	netrecovery_reset();
	netrecovery_cleanup_begin(); // zero is a valid start time
	now = 100000;
	assert(!netrecovery_take_hang()); // unrelated cleanup does not request recovery
	netrecovery_request();
	assert(netrecovery_take_hang()); // Restart during existing stuck cleanup
	assert(!netrecovery_take_hang()); // consume only once
	netrecovery_reset();
	now = 200000;
	netrecovery_request();
	netrecovery_cleanup_begin();
	now += HBC_NET_CLEANUP_TIMEOUT_MS - 1;
	assert(!netrecovery_take_hang());
	now++;
	assert(netrecovery_take_hang()); // Restart led to stuck cleanup
	assert(!netrecovery_take_hang());
	netrecovery_reset();
	netrecovery_request();
	netrecovery_cleanup_begin();
	netrecovery_cleanup_complete();
	now += 100000;
	assert(!netrecovery_take_hang()); // cleanup finished normally
	netrecovery_cleanup_begin();
	now += HBC_NET_CLEANUP_TIMEOUT_MS;
	netrecovery_ready();
	assert(!netrecovery_take_hang()); // old requests cannot affect later work

	// The listener coming up while a Restart is asked for keeps its request.
	{
		volatile bool restart = true;

		netrecovery_reset();
		netrecovery_request();
		netrecovery_ready_unless(&restart);
		netrecovery_cleanup_begin();
		now += HBC_NET_CLEANUP_TIMEOUT_MS;
		assert(netrecovery_take_hang());
		restart = false;
		netrecovery_reset();
		netrecovery_request();
		netrecovery_ready_unless(&restart);
		netrecovery_cleanup_begin();
		now += HBC_NET_CLEANUP_TIMEOUT_MS;
		assert(!netrecovery_take_hang());
	}
	netrecovery_request();
	netrecovery_reset();
	assert(!netrecovery_take_hang()); // new boot has no pending request
	// Automatic fault recovery uses the same supervisor without any user input.
	netrecovery_reset();
	netrecovery_request(); // failure arms supervision before entering cleanup
	netrecovery_cleanup_begin();
	now += HBC_NET_CLEANUP_TIMEOUT_MS;
	assert(netrecovery_take_hang());
	netrecovery_reset();
	// A failed start whose cleanup returns is left to the menu's own retry
	// backoff: no channel reload, however long the network stays down.
	netrecovery_request();
	netrecovery_cleanup_begin();
	netrecovery_cleanup_complete();
	now += 10 * HBC_NET_CLEANUP_TIMEOUT_MS;
	assert(!netrecovery_take_hang());
	// After a cancelled start the cleanup may wait out a slow IOS step: the
	// 5 s timeout must not fire, the start's 30 s one does.
	netrecovery_reset();
	netrecovery_request();
	netrecovery_cleanup_begin_after_start();
	now += HBC_NET_CLEANUP_TIMEOUT_MS;
	assert(!netrecovery_take_hang());
	now += HBC_NET_CLEANUP_AFTER_START_TIMEOUT_MS - HBC_NET_CLEANUP_TIMEOUT_MS - 1;
	assert(!netrecovery_take_hang());
	now++;
	assert(netrecovery_take_hang());
	// and the next ordinary cleanup is back to 5 s
	netrecovery_reset();
	netrecovery_request();
	netrecovery_cleanup_begin();
	now += HBC_NET_CLEANUP_TIMEOUT_MS;
	assert(netrecovery_take_hang());
	return 0;
}
