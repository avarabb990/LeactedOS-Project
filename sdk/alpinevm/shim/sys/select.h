#ifndef SHIM_SELECT_H
#define SHIM_SELECT_H
typedef struct { unsigned long fds_bits[32]; } fd_set;   /* only so virtio.h parses; never used */
#endif
