#ifndef VMRT_H
#define VMRT_H
#include <stdint.h>
/* hand the runtime the huge RAM block: allocations of 1 MB or more (the guest's RAM) are carved from it */
void vmrt_set_big(void *base, uint32_t size);
#endif
