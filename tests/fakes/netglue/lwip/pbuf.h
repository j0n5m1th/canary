#pragma once

#include <stddef.h>

#include "lwip/err.h"

#ifdef __cplusplus
extern "C" {
#endif

// lwIP's default for this build: TCP_MSS (1460, src/lwipopts.h) + 40 + 14 link header, rounded up
// to MEM_ALIGNMENT 4. Nothing in lwipopts.h sets it, so it is computed, not read.
#define PBUF_POOL_BUFSIZE 1516

typedef enum { PBUF_TRANSPORT, PBUF_IP, PBUF_LINK, PBUF_RAW_TX, PBUF_RAW } pbuf_layer;
typedef enum { PBUF_RAM, PBUF_ROM, PBUF_REF, PBUF_POOL } pbuf_type;

// Same shape as lwIP's: a chain, tot_len being the sum from this node down.
struct pbuf {
  struct pbuf *next;
  void *payload;
  u16_t tot_len;
  u16_t len;
  u8_t type_internal;
  u8_t flags;
  u8_t ref;
};

struct pbuf *pbuf_alloc(pbuf_layer layer, u16_t length, pbuf_type type);
u8_t pbuf_free(struct pbuf *p);
void pbuf_ref(struct pbuf *p);
u16_t pbuf_copy_partial(const struct pbuf *p, void *dataptr, u16_t len, u16_t offset);
err_t pbuf_take(struct pbuf *buf, const void *dataptr, u16_t len);

#ifdef __cplusplus
}
#endif
