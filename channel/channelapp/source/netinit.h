#ifndef HBC_NETINIT_H
#define HBC_NETINIT_H

#include <stdbool.h>
#include <gctypes.h>

// Waits for netjoin's start (sdk/netjoin), which has its own time limits: 60 s
// for the address, 30 s for an IOS call. -ECANCELED once *stop or *restart is
// set, else netjoin_status(). Cancellation does not need the TCP mutex.
s32 netinit_wait(const volatile bool *stop, const volatile bool *restart);

#endif
