#ifndef ALPINENET_H
#define ALPINENET_H
#include <stdint.h>
struct leact_api; struct VM;
void anet_init(const struct leact_api *api, struct VM *vm);
void anet_guest_frame(const uint8_t *frame, int len);   /* a frame the guest sent */
void anet_poll(void);                                    /* call once per frame */
#endif
