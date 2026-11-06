#ifndef _BLOB_H_
#define _BLOB_H_

#include <stdbool.h>
#include <sys/types.h>

void *blob_alloc(size_t size);
void blob_free(void *p);
bool blob_try_free(void *p);

#endif
