#ifndef HBC_NETRECOVERY_H
#define HBC_NETRECOVERY_H

#include <gctypes.h>
#include <stdbool.h>

// Closing the network waits for IOS, which may never answer. The
// TCP worker reports each cleanup here without taking its own mutex, so the
// menu can see one that has hung: the network is then off until HBC starts
// again, but nothing else waits on it.
#define HBC_NET_CLEANUP_TIMEOUT_MS 5000u

void netrecovery_reset(void);
// A restart or a failure is about to clean up: watch that cleanup.
void netrecovery_request(void);
// The listener is up again: forget any earlier request.
void netrecovery_ready(void);
// The same, unless *restart is set: checked and cleared with interrupts off,
// so a Restart network asked for in between keeps its watched cleanup.
// The menu sets *restart before it calls netrecovery_request().
void netrecovery_ready_unless(const volatile bool *restart);
void netrecovery_cleanup_begin(void);
// The same, for a cleanup that has to wait out an IOS step a cancelled start
// left in flight: one IOS call can legitimately take as long as netjoin allows
// it (WiiConnect24's start-up, NETJOIN_KD_MS, 60 s), and the handles close
// after it, so a reload before that would call a slow IOS hung. The 60 s wait
// for an address is many short calls: it does not count.
#define HBC_NET_CLEANUP_AFTER_START_TIMEOUT_MS 65000u
void netrecovery_cleanup_begin_after_start(void);
void netrecovery_cleanup_complete(void);
// The network's thread is about to wait for IOS in one call, which cannot take
// timeout_ms if IOS is alive; and it has come back. For the calls made while the
// network is up: an IOS that goes silent then leaves the thread in accept() for
// good. Only calls count, so nothing the thread does on a drive, or no work at
// all, ever looks like a hang.
void netrecovery_call_begin(u32 timeout_ms);
void netrecovery_call_end(void);
// True once when a watched cleanup has not returned for the timeout (and
// once more for each Restart network asked for after it), or a call has not.
// Makes no IOS call.
bool netrecovery_take_hang(void);

#endif
