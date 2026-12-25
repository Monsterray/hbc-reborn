// Host stand-in for libogc's network.h: what hbc_netlog.h uses. test.c
// implements the calls as a scripted fake network.
#ifndef __NETWORK_H__
#define __NETWORK_H__

#include <gctypes.h>

#define AF_INET 2
#define SOCK_STREAM 1
#define IPPROTO_IP 0

struct in_addr { u32 s_addr; };
struct sockaddr { u8 sa_len; u8 sa_family; char sa_data[14]; };
struct sockaddr_in {
	u8 sin_len;
	u8 sin_family;
	u16 sin_port;
	struct in_addr sin_addr;
	s8 sin_zero[8];
};
struct pollsd { s32 socket; u32 events; u32 revents; };

s32 net_init(void);
typedef s32 (*netcallback)(s32 result, void *usrdata);
s32 net_init_async(netcallback cb, void *usrdata);
void net_deinit(void);
s32 net_get_status(void);
s32 net_socket(u32 domain, u32 type, u32 protocol);
s32 net_connect(s32 s, struct sockaddr *sa, u32 len);
s32 net_write(s32 s, const void *data, s32 size);
s32 net_recv(s32 s, void *mem, s32 len, u32 flags);
s32 net_close(s32 s);
s32 net_fcntl(s32 s, u32 cmd, u32 flags);
s32 net_poll(struct pollsd *sds, s32 nsds, s32 timeout);
s32 net_shutdown(s32 s, u32 how);

#endif
