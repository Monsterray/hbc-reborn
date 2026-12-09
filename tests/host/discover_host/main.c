// discover_is_query (channel/channelapp/source/discover.h) on a PC, for
// tests/host/test_discover.py. Exits 0 when every check holds.

#include <assert.h>
#include <string.h>
#include "discover.h"

int main(void)
{
	u8 q[96] = "HBCU";
	u8 reply[96] = "HBCU\x01\x00\x10";

	assert(discover_is_query(q, 16, 53000));
	assert(!discover_is_query(q, 16, 4299));      // a console's own port
	assert(!discover_is_query(q, 12, 53000));     // short
	assert(!discover_is_query(q, 17, 53000));     // long
	assert(!discover_is_query(reply, 16, 53000)); // a reply: version 1
	assert(!discover_is_query(reply, 28, 4299));
	q[3] = 'V';
	assert(!discover_is_query(q, 16, 53000));
	return 0;
}
