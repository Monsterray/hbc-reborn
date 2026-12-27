#ifndef _TCP_H_
#define _TCP_H_

#include <gctypes.h>
#include <ogc/mutex.h>

s32 tcp_socket (void);
s32 tcp_connect (char *host, u16 port);
s32 tcp_listen (u16 port, s32 backlog);

bool tcp_read (s32 s, u8 *buffer, u32 length, const mutex_t *mutex, u32 *progress);
bool tcp_read_timeout (s32 s, u8 *buffer, u32 length, const mutex_t *mutex,
					   u32 *progress, s32 timeout_ms);
bool tcp_write (s32 s, const u8 *buffer, u32 length, const mutex_t *mutex,
				u32 *progress);
void tcp_close (s32 s);
const char *tcp_last_failure (void);

// The calling thread's longest call into IOS's network, and the accepts it
// made, as HBCS fields (tcp_longest_json); tcp_accept is net_accept, timed.
struct sockaddr;
void tcp_measure_this_thread (void);
int tcp_longest_json (char *buf, int size);
s32 tcp_accept (s32 s, struct sockaddr *sa, u32 *len);

// Around each call into IOS's network on the measured thread: the menu watches
// that it comes back (netrecovery.h), and it counts for the longest call unless
// op is NULL. ms: what no such call takes while IOS is alive.
s64 tcp_call_begin (u32 ms);
void tcp_call_end (const char *op, s64 t0);
// Our sockets do not block, and a poll waits 10 s at most; the longest call
// measured on a Wii took 3.6 s.
#define TCP_CALL_MS 30000
// A blocking send to a PC that is gone returns only when TCP gives up (190 s).
#define TCP_SEND_CALL_MS (5 * 60 * 1000)
#define TCP_CALL(op, expr) ({ \
	s64 _t0 = tcp_call_begin (TCP_CALL_MS); \
	s32 _res = (expr); \
	tcp_call_end (op, _t0); \
	_res; })

#endif

