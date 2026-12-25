#include <errno.h>
#include <unistd.h>

#include "../../../sdk/netjoin/netjoin.h"
#include "netinit.h"

s32 netinit_wait(const volatile bool *stop, const volatile bool *restart) {
	s32 status;

	for (;;) {
		if (*stop || *restart)
			return -ECANCELED;
		status = netjoin_status();
		if (status != -EBUSY)
			return status;
		usleep(50 * 1000);
	}
}
