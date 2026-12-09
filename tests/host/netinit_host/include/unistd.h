// The harness fakes usleep: a stub header, so no POSIX one is needed.
#pragma once
typedef unsigned useconds_t;
int usleep(useconds_t us);
