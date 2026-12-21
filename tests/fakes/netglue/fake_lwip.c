#include "fake_lwip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fake_thread.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/udp.h"

// ---------------------------------------------------------------------------------------------
// State. Everything is in static tables: a pcb or pbuf node that was released stays addressable
// (a tombstone), so a client that touches it afterwards is reported instead of corrupting memory.
// Slots are reused round-robin, so a stale pointer is only misread after the table wraps.

#define FAKE_PCB_SLOTS 256
#define FAKE_UDP_SLOTS 16
#define FAKE_PBUF_NODES 512
#define FAKE_UDP_QUEUE 16
#define FAKE_UDP_MAX_LEN 1536
#define FAKE_DEFAULT_PCB_POOL 10  // MEMP_NUM_TCP_PCB in src/lwipopts.h
#define FAKE_DEFAULT_PBUF_POOL 8
#define FAKE_DEFAULT_SNDBUF 5840

enum { LIFE_FREE = 0, LIFE_LIVE, LIFE_CLOSED, LIFE_ABORTED, LIFE_FREED_BY_STACK };

typedef struct {
  struct pbuf pb;  // first member: a struct pbuf * is a node *
  int in_use;
  int from_pool;
  int held;  // refused by the client; lwIP (the fake) owns it
} fake_node_t;

typedef struct {
  struct tcp_pcb pcb;  // first member: a struct tcp_pcb * is a fake_pcb_t *
  int life;
  ip4_addr_t remote;
  uint16_t remote_port;
  int connect_called;
  uint8_t *wbuf;
  size_t wlen;
  size_t wcap;
  unsigned write_calls;
  unsigned output_calls;
  unsigned queued_writes;
  uint64_t delivered;
  uint64_t acked;
  struct pbuf *held;
} fake_pcb_t;

typedef struct {
  struct udp_pcb pcb;
  int live;
} fake_udp_t;

typedef struct {
  uint8_t data[FAKE_UDP_MAX_LEN];
  size_t len;
  ip4_addr_t to;
  uint16_t port;
} fake_dgram_t;

static fake_pcb_t s_pcbs[FAKE_PCB_SLOTS];
static fake_udp_t s_udps[FAKE_UDP_SLOTS];
static fake_node_t s_nodes[FAKE_PBUF_NODES];
static fake_dgram_t s_dgrams[FAKE_UDP_QUEUE];
static unsigned s_dgram_head;
static unsigned s_dgram_count;
static unsigned s_pcb_cursor;
static unsigned s_node_cursor;
static unsigned s_udp_cursor;

static fake_lwip_fail_fn s_fail_hook;
static unsigned s_violations;
static char s_last_violation[200];
static uintptr_t s_owner_thread;

static unsigned s_pcb_pool;
static unsigned s_pbuf_pool_avail;
static unsigned s_sndbuf;
static struct tcp_pcb *s_last_pcb;
static int s_connect_attempts;
static err_t s_connect_result;
static unsigned s_write_calls_total;
static err_t s_write_fail_err;
static unsigned s_write_fail_count;
static unsigned s_write_fail_number;
static err_t s_write_fail_number_err;
static err_t s_output_fail_err;
static unsigned s_output_fail_count;
static err_t s_close_fail_err;
static unsigned s_close_fail_count;
static err_t s_udp_fail_err;
static unsigned s_udp_fail_count;
static unsigned s_pbuf_alloc_fail_count;

// ---------------------------------------------------------------------------------------------
// Violations

static void fail(const char *msg) {
  ++s_violations;
  snprintf(s_last_violation, sizeof s_last_violation, "%s", msg);
  if (s_fail_hook != NULL) {
    s_fail_hook(msg);
    return;
  }
  fprintf(stderr, "fake_lwip: %s\n", msg);
  abort();
}

static void check_thread(void) {
  if (s_owner_thread != 0 && fake_thread_current_id() != s_owner_thread) {
    fail("lwIP called from a thread other than the one that reset the fake");
  }
}

void fake_lwip_set_fail_hook(fake_lwip_fail_fn hook) {
  s_fail_hook = hook;
}

unsigned fake_lwip_violation_count(void) {
  return s_violations;
}

const char *fake_lwip_last_violation(void) {
  return s_last_violation;
}

// ---------------------------------------------------------------------------------------------
// pbufs

static fake_node_t *node_of(const struct pbuf *p) {
  const char *c = (const char *)p;
  const char *base = (const char *)s_nodes;
  if (c < base || c >= base + sizeof s_nodes || (size_t)(c - base) % sizeof(fake_node_t) != 0) {
    return NULL;
  }
  return (fake_node_t *)(void *)(uintptr_t)c;
}

static fake_node_t *node_take(void) {
  for (unsigned i = 0; i < FAKE_PBUF_NODES; ++i) {
    s_node_cursor = (s_node_cursor + 1u) % FAKE_PBUF_NODES;
    fake_node_t *n = &s_nodes[s_node_cursor];
    if (!n->in_use) {
      memset(n, 0, sizeof *n);
      n->in_use = 1;
      n->pb.ref = 1;
      return n;
    }
  }
  fail("fake pbuf node table exhausted (a client leaks pbufs)");
  return NULL;
}

// Releases one node: its payload and, for a PBUF_POOL node, the pool slot.
static void node_release(fake_node_t *n) {
  if (n->from_pool) {
    ++s_pbuf_pool_avail;
  }
  free(n->pb.payload);
  n->pb.payload = NULL;
  n->in_use = 0;
  n->held = 0;
}

// A chain of nodes carrying `len` bytes, each at most `node_size` (0: one node). `pool` marks the
// nodes as drawn from the PBUF_POOL. NULL when the pool or node table cannot cover it.
static struct pbuf *chain_alloc(size_t len, size_t node_size, int pool) {
  size_t n_nodes = 1;
  if (node_size != 0 && len > node_size) {
    n_nodes = (len + node_size - 1) / node_size;
  }
  if (pool && s_pbuf_pool_avail < n_nodes) {
    return NULL;
  }
  struct pbuf *head = NULL;
  struct pbuf **tail = &head;
  size_t remaining = len;
  for (size_t i = 0; i < n_nodes; ++i) {
    fake_node_t *n = node_take();
    if (n == NULL) {
      if (head != NULL) {
        pbuf_free(head);
      }
      return NULL;
    }
    size_t this_len = (node_size != 0 && remaining > node_size) ? node_size : remaining;
    n->pb.payload = calloc(this_len != 0 ? this_len : 1, 1);
    n->pb.len = (u16_t)this_len;
    n->pb.tot_len = (u16_t)remaining;
    n->from_pool = pool;
    if (pool) {
      --s_pbuf_pool_avail;
    }
    remaining -= this_len;
    *tail = &n->pb;
    tail = &n->pb.next;
  }
  return head;
}

static void chain_fill(struct pbuf *p, const void *bytes, size_t len) {
  const uint8_t *src = (const uint8_t *)bytes;
  size_t off = 0;
  for (struct pbuf *q = p; q != NULL && off < len; q = q->next) {
    memcpy(q->payload, src + off, q->len);
    off += q->len;
  }
}

struct pbuf *pbuf_alloc(pbuf_layer layer, u16_t length, pbuf_type type) {
  (void)layer;
  check_thread();
  if (s_pbuf_alloc_fail_count != 0) {
    --s_pbuf_alloc_fail_count;
    return NULL;
  }
  if (type == PBUF_POOL) {
    return chain_alloc(length, PBUF_POOL_BUFSIZE, 1);
  }
  if (type == PBUF_RAM) {
    return chain_alloc(length, 0, 0);
  }
  // PBUF_ROM / PBUF_REF: one node whose payload the caller supplies.
  fake_node_t *n = node_take();
  if (n == NULL) {
    return NULL;
  }
  n->pb.len = length;
  n->pb.tot_len = length;
  return &n->pb;
}

u8_t pbuf_free(struct pbuf *p) {
  check_thread();
  u8_t count = 0;
  while (p != NULL) {
    fake_node_t *n = node_of(p);
    if (n == NULL) {
      fail("pbuf_free of a pointer that is not a pbuf");
      return count;
    }
    if (!n->in_use) {  // lwIP: freeing a pbuf twice corrupts the heap or the pool.
      fail("pbuf_free of a pbuf that was already freed (double free)");
      return count;
    }
    if (n->held) {
      fail("pbuf_free of a pbuf that lwIP kept after the recv callback returned an error");
      return count;
    }
    if (--n->pb.ref != 0) {
      break;
    }
    struct pbuf *next = n->pb.next;
    node_release(n);
    ++count;
    p = next;
  }
  return count;
}

void pbuf_ref(struct pbuf *p) {
  check_thread();
  fake_node_t *n = p != NULL ? node_of(p) : NULL;
  if (n == NULL || !n->in_use) {
    fail("pbuf_ref of a pbuf that was freed");
    return;
  }
  ++n->pb.ref;
}

u16_t pbuf_copy_partial(const struct pbuf *p, void *dataptr, u16_t len, u16_t offset) {
  check_thread();
  fake_node_t *head = p != NULL ? node_of(p) : NULL;
  if (head == NULL || !head->in_use) {
    fail("pbuf_copy_partial of a pbuf that was freed");
    return 0;
  }
  u16_t copied = 0;
  uint8_t *dst = (uint8_t *)dataptr;
  for (const struct pbuf *q = p; q != NULL && copied < len; q = q->next) {
    if (offset >= q->len) {
      offset = (u16_t)(offset - q->len);
      continue;
    }
    u16_t n = (u16_t)(q->len - offset);
    if (n > (u16_t)(len - copied)) {
      n = (u16_t)(len - copied);
    }
    memcpy(dst + copied, (const uint8_t *)q->payload + offset, n);
    copied = (u16_t)(copied + n);
    offset = 0;
  }
  return copied;
}

err_t pbuf_take(struct pbuf *buf, const void *dataptr, u16_t len) {
  check_thread();
  fake_node_t *head = buf != NULL ? node_of(buf) : NULL;
  if (head == NULL || !head->in_use) {
    fail("pbuf_take into a pbuf that was freed");
    return ERR_ARG;
  }
  if (len > buf->tot_len) {
    return ERR_ARG;
  }
  chain_fill(buf, dataptr, len);
  return ERR_OK;
}

// ---------------------------------------------------------------------------------------------
// Addresses

int ip4addr_aton(const char *cp, ip4_addr_t *addr) {
  uint8_t b[4];
  for (int i = 0; i < 4; ++i) {
    if (*cp < '0' || *cp > '9') {
      return 0;
    }
    unsigned v = 0;
    while (*cp >= '0' && *cp <= '9') {
      v = v * 10u + (unsigned)(*cp - '0');
      if (v > 255u) {
        return 0;
      }
      ++cp;
    }
    b[i] = (uint8_t)v;
    if (i < 3) {
      if (*cp != '.') {
        return 0;
      }
      ++cp;
    }
  }
  if (*cp != '\0') {
    return 0;
  }
  if (addr != NULL) {
    memcpy(&addr->addr, b, 4);
  }
  return 1;
}

char *ip4addr_ntoa_r(const ip4_addr_t *addr, char *buf, int buflen) {
  uint8_t b[4];
  memcpy(b, &addr->addr, 4);
  int n = snprintf(buf, (size_t)buflen, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
  return (n < 0 || n >= buflen) ? NULL : buf;
}

// ---------------------------------------------------------------------------------------------
// Lifecycle and configuration

static void pcb_wipe(fake_pcb_t *f) {
  free(f->wbuf);
  memset(f, 0, sizeof *f);
}

void fake_lwip_reset(void) {
  for (unsigned i = 0; i < FAKE_PCB_SLOTS; ++i) {
    pcb_wipe(&s_pcbs[i]);
  }
  for (unsigned i = 0; i < FAKE_PBUF_NODES; ++i) {
    free(s_nodes[i].pb.payload);
    memset(&s_nodes[i], 0, sizeof s_nodes[i]);
  }
  memset(s_udps, 0, sizeof s_udps);
  s_dgram_head = 0;
  s_dgram_count = 0;
  s_pcb_cursor = 0;
  s_node_cursor = 0;
  s_udp_cursor = 0;
  s_violations = 0;
  s_last_violation[0] = '\0';
  s_owner_thread = fake_thread_current_id();
  s_pcb_pool = FAKE_DEFAULT_PCB_POOL;
  s_pbuf_pool_avail = FAKE_DEFAULT_PBUF_POOL;
  s_sndbuf = FAKE_DEFAULT_SNDBUF;
  s_last_pcb = NULL;
  s_connect_attempts = 0;
  s_connect_result = ERR_OK;
  s_write_calls_total = 0;
  s_write_fail_count = 0;
  s_write_fail_number = 0;
  s_output_fail_count = 0;
  s_close_fail_count = 0;
  s_udp_fail_count = 0;
  s_pbuf_alloc_fail_count = 0;
  fake_clock_set_us(0);
}

int fake_lwip_leaks(void) {
  int leaks = 0;
  for (unsigned i = 0; i < FAKE_PCB_SLOTS; ++i) {
    leaks += s_pcbs[i].life == LIFE_LIVE;
  }
  for (unsigned i = 0; i < FAKE_PBUF_NODES; ++i) {
    leaks += s_nodes[i].in_use != 0;
  }
  for (unsigned i = 0; i < FAKE_UDP_SLOTS; ++i) {
    leaks += s_udps[i].live != 0;
  }
  return leaks;
}

void fake_lwip_set_pcb_pool(unsigned n) {
  s_pcb_pool = n;
}
void fake_lwip_set_pbuf_pool(unsigned n) {
  s_pbuf_pool_avail = n;
}
void fake_lwip_fail_next_pbuf_alloc(unsigned count) {
  s_pbuf_alloc_fail_count = count;
}
void fake_lwip_set_sndbuf(unsigned bytes) {
  s_sndbuf = bytes;
}
unsigned fake_lwip_pbuf_pool_available(void) {
  return s_pbuf_pool_avail;
}

// ---------------------------------------------------------------------------------------------
// tcp: the client side (what firmware calls)

static fake_pcb_t *pcb_of(const struct tcp_pcb *pcb) {
  const char *c = (const char *)pcb;
  const char *base = (const char *)s_pcbs;
  if (c < base || c >= base + sizeof s_pcbs || (size_t)(c - base) % sizeof(fake_pcb_t) != 0) {
    return NULL;
  }
  return (fake_pcb_t *)(void *)(uintptr_t)c;
}

static unsigned live_pcbs(void) {
  unsigned n = 0;
  for (unsigned i = 0; i < FAKE_PCB_SLOTS; ++i) {
    n += s_pcbs[i].life == LIFE_LIVE;
  }
  return n;
}

// The pcb a client call may use, or NULL after reporting why not.
static fake_pcb_t *use_pcb(struct tcp_pcb *pcb, const char *fn) {
  check_thread();
  fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  char what[120];
  if (f == NULL) {
    snprintf(what, sizeof what, "%s on a NULL or foreign pcb", fn);
    fail(what);
    return NULL;
  }
  const char *why = NULL;
  switch (f->life) {
    case LIFE_LIVE:
      return f;
    case LIFE_CLOSED:
      why = "after tcp_close() on it";
      break;
    case LIFE_ABORTED:
      why = "after tcp_abort() on it (or a recv callback that returned ERR_ABRT)";
      break;
    case LIFE_FREED_BY_STACK:
      why = "after lwIP freed it (err callback)";
      break;
    default:
      why = "on a pcb that was never allocated";
      break;
  }
  snprintf(what, sizeof what, "%s %s", fn, why);
  fail(what);
  return NULL;
}

struct tcp_pcb *tcp_new(void) {
  check_thread();
  if (live_pcbs() >= s_pcb_pool) {
    return NULL;
  }
  for (unsigned i = 0; i < FAKE_PCB_SLOTS; ++i) {
    s_pcb_cursor = (s_pcb_cursor + 1u) % FAKE_PCB_SLOTS;
    fake_pcb_t *f = &s_pcbs[s_pcb_cursor];
    if (f->life == LIFE_LIVE) {
      continue;
    }
    pcb_wipe(f);
    f->life = LIFE_LIVE;
    f->pcb.state = CLOSED;
    f->pcb.prio = TCP_PRIO_NORMAL;
    f->pcb.fake_slot = (int)s_pcb_cursor;
    s_last_pcb = &f->pcb;
    return &f->pcb;
  }
  fail("fake pcb table exhausted");
  return NULL;
}

void tcp_arg(struct tcp_pcb *pcb, void *arg) {
  fake_pcb_t *f = use_pcb(pcb, "tcp_arg");
  if (f != NULL) {
    f->pcb.callback_arg = arg;
  }
}
void tcp_recv(struct tcp_pcb *pcb, tcp_recv_fn recv) {
  fake_pcb_t *f = use_pcb(pcb, "tcp_recv");
  if (f != NULL) {
    f->pcb.recv = recv;
  }
}
void tcp_sent(struct tcp_pcb *pcb, tcp_sent_fn sent) {
  fake_pcb_t *f = use_pcb(pcb, "tcp_sent");
  if (f != NULL) {
    f->pcb.sent = sent;
  }
}
void tcp_err(struct tcp_pcb *pcb, tcp_err_fn err) {
  fake_pcb_t *f = use_pcb(pcb, "tcp_err");
  if (f != NULL) {
    f->pcb.errf = err;
  }
}
void tcp_poll(struct tcp_pcb *pcb, tcp_poll_fn poll, u8_t interval) {
  (void)interval;
  fake_pcb_t *f = use_pcb(pcb, "tcp_poll");
  if (f != NULL) {
    f->pcb.poll = poll;
  }
}
void tcp_setprio(struct tcp_pcb *pcb, u8_t prio) {
  fake_pcb_t *f = use_pcb(pcb, "tcp_setprio");
  if (f != NULL) {
    f->pcb.prio = prio;
  }
}

err_t tcp_connect(struct tcp_pcb *pcb, const ip_addr_t *ipaddr, u16_t port,
                  tcp_connected_fn connected) {
  fake_pcb_t *f = use_pcb(pcb, "tcp_connect");
  if (f == NULL) {
    return ERR_ARG;
  }
  ++s_connect_attempts;
  if (f->connect_called) {
    fail("tcp_connect called twice on one pcb");
    return ERR_ISCONN;
  }
  if (s_connect_result != ERR_OK) {
    return s_connect_result;
  }
  f->connect_called = 1;
  f->remote = *ipaddr;
  f->pcb.remote_ip = *ipaddr;
  f->pcb.remote_port = port;
  f->remote_port = port;
  f->pcb.connected = connected;
  f->pcb.state = SYN_SENT;
  return ERR_OK;
}

err_t tcp_write(struct tcp_pcb *pcb, const void *dataptr, u16_t len, u8_t apiflags) {
  (void)apiflags;
  fake_pcb_t *f = use_pcb(pcb, "tcp_write");
  if (f == NULL) {
    return ERR_ARG;
  }
  ++s_write_calls_total;
  ++f->write_calls;
  if (s_write_fail_count != 0) {
    --s_write_fail_count;
    return s_write_fail_err;
  }
  if (s_write_fail_number != 0 && s_write_calls_total == s_write_fail_number) {
    return s_write_fail_number_err;
  }
  if (len > 0 && dataptr == NULL) {
    return ERR_ARG;
  }
  if (len > tcp_sndbuf(pcb)) {
    return ERR_MEM;
  }
  if (f->wlen + len > f->wcap) {
    size_t cap = f->wcap != 0 ? f->wcap : 256;
    while (cap < f->wlen + len) {
      cap *= 2;
    }
    uint8_t *grown = (uint8_t *)realloc(f->wbuf, cap);
    if (grown == NULL) {
      return ERR_MEM;
    }
    f->wbuf = grown;
    f->wcap = cap;
  }
  if (len > 0) {
    memcpy(f->wbuf + f->wlen, dataptr, len);
  }
  f->wlen += len;
  ++f->queued_writes;
  return ERR_OK;
}

err_t tcp_output(struct tcp_pcb *pcb) {
  fake_pcb_t *f = use_pcb(pcb, "tcp_output");
  if (f == NULL) {
    return ERR_ARG;
  }
  ++f->output_calls;
  if (s_output_fail_count != 0) {
    --s_output_fail_count;
    return s_output_fail_err;
  }
  return ERR_OK;
}

void tcp_recved(struct tcp_pcb *pcb, u16_t len) {
  fake_pcb_t *f = use_pcb(pcb, "tcp_recved");
  if (f == NULL) {
    return;
  }
  f->acked += len;
  if (f->acked > f->delivered) {  // told lwIP it consumed more than it was given
    fail("tcp_recved acknowledged more bytes than were delivered");
  }
}

static void release_held(fake_pcb_t *f) {
  if (f->held == NULL) {
    return;
  }
  // lwIP frees the refused data itself when the connection goes away (tcp_pcb_purge); modeled, not
  // checked against the lwIP sources, which are not in this repo.
  struct pbuf *p = f->held;
  f->held = NULL;
  for (struct pbuf *q = p; q != NULL;) {
    fake_node_t *n = node_of(q);
    struct pbuf *next = q->next;
    if (n != NULL && n->in_use) {
      node_release(n);
    }
    q = next;
  }
}

err_t tcp_close(struct tcp_pcb *pcb) {
  fake_pcb_t *f = use_pcb(pcb, "tcp_close");
  if (f == NULL) {
    return ERR_ARG;
  }
  if (s_close_fail_count != 0) {
    --s_close_fail_count;
    return s_close_fail_err;
  }
  release_held(f);
  f->life = LIFE_CLOSED;
  f->pcb.state = FIN_WAIT_1;
  return ERR_OK;
}

void tcp_abort(struct tcp_pcb *pcb) {
  fake_pcb_t *f = use_pcb(pcb, "tcp_abort");
  if (f == NULL) {
    return;
  }
  release_held(f);
  f->life = LIFE_ABORTED;
  f->pcb.state = CLOSED;
}

u16_t tcp_sndbuf(const struct tcp_pcb *pcb) {
  const fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  if (f == NULL) {
    return 0;
  }
  return f->wlen >= s_sndbuf ? 0 : (u16_t)(s_sndbuf - f->wlen);
}

u16_t tcp_sndqueuelen(const struct tcp_pcb *pcb) {
  const fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  return f == NULL ? 0 : (u16_t)f->queued_writes;
}

// ---------------------------------------------------------------------------------------------
// tcp: the peer side (what a test scripts)

static fake_pcb_t *peer_pcb(struct tcp_pcb *pcb, const char *fn) {
  check_thread();
  fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  if (f == NULL) {
    fail("peer call on a NULL or foreign pcb");
    return NULL;
  }
  if (f->life == LIFE_ABORTED || f->life == LIFE_FREED_BY_STACK) {
    char what[120];
    snprintf(what, sizeof what, "%s on a pcb that is already gone (aborted or freed)", fn);
    fail(what);
    return NULL;
  }
  return f;
}

// After any callback into the client: ERR_ABRT and tcp_abort() must go together (lwIP must not
// touch the freed pcb; lwip_tcp_callback_result() is the rule).
static void check_callback_result(fake_pcb_t *f, err_t r, const char *which) {
  char what[160];
  if (f->life == LIFE_ABORTED && r != ERR_ABRT) {
    snprintf(what, sizeof what, "%s callback aborted the pcb but did not return ERR_ABRT", which);
    fail(what);
  } else if (f->life != LIFE_ABORTED && r == ERR_ABRT) {
    snprintf(what, sizeof what, "%s callback returned ERR_ABRT without tcp_abort()", which);
    fail(what);
    f->life = LIFE_ABORTED;
  }
}

struct tcp_pcb *fake_tcp_last_pcb(void) {
  return s_last_pcb;
}

int fake_tcp_connect_attempts(void) {
  return s_connect_attempts;
}

const ip4_addr_t *fake_tcp_connect_addr(const struct tcp_pcb *pcb, uint16_t *port) {
  const fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  if (f == NULL || !f->connect_called) {
    return NULL;
  }
  if (port != NULL) {
    *port = f->remote_port;
  }
  return &f->remote;
}

void fake_tcp_set_connect_result(err_t e) {
  s_connect_result = e;
}

err_t fake_tcp_accept(struct tcp_pcb *pcb) {
  fake_pcb_t *f = peer_pcb(pcb, "fake_tcp_accept");
  if (f == NULL || f->life != LIFE_LIVE) {
    return ERR_OK;
  }
  if (f->pcb.state != SYN_SENT) {
    fail("fake_tcp_accept on a pcb that is not connecting");
    return ERR_OK;
  }
  f->pcb.state = ESTABLISHED;
  err_t r = ERR_OK;
  if (f->pcb.connected != NULL) {
    r = f->pcb.connected(f->pcb.callback_arg, &f->pcb, ERR_OK);
    check_callback_result(f, r, "connected");
  }
  return r;
}

void fake_tcp_peer_abort_err(struct tcp_pcb *pcb, err_t e) {
  fake_pcb_t *f = peer_pcb(pcb, "fake_tcp_peer_abort_err");
  if (f == NULL || f->life != LIFE_LIVE) {
    return;  // the client already closed it; lwIP has no callback to run
  }
  release_held(f);
  f->life = LIFE_FREED_BY_STACK;  // the pcb is gone before the callback runs
  f->pcb.state = CLOSED;
  if (f->pcb.errf != NULL) {
    f->pcb.errf(f->pcb.callback_arg, e);
  }
}

void fake_tcp_refuse(struct tcp_pcb *pcb, err_t err) {
  fake_tcp_peer_abort_err(pcb, err);
}

void fake_tcp_peer_reset(struct tcp_pcb *pcb) {
  fake_tcp_peer_abort_err(pcb, ERR_RST);
}

// Hands one chain to the client's recv callback and applies lwIP's rules to the result.
static err_t hand_over(fake_pcb_t *f, struct pbuf *p) {
  err_t r = f->pcb.recv(f->pcb.callback_arg, &f->pcb, p, ERR_OK);
  check_callback_result(f, r, "recv");
  if (r != ERR_OK && r != ERR_ABRT) {
    fake_node_t *n = node_of(p);
    if (n == NULL || !n->in_use) {
      fail("recv callback freed the pbuf yet returned an error (lwIP would keep and redeliver it)");
      return r;
    }
    n->held = 1;
    f->held = p;
  }
  return r;
}

static err_t deliver_segments(struct tcp_pcb *pcb, const void *bytes, size_t len,
                              size_t segment_size, size_t node_size) {
  fake_pcb_t *f = peer_pcb(pcb, "fake_tcp_deliver");
  if (f == NULL || len == 0) {
    return ERR_OK;
  }
  if (f->held != NULL) {
    fail("fake_tcp_deliver while a refused pbuf is held; call fake_tcp_redeliver_held() first");
    return ERR_OK;
  }
  const uint8_t *src = (const uint8_t *)bytes;
  size_t off = 0;
  err_t r = ERR_OK;
  while (off < len && f->life == LIFE_LIVE && r == ERR_OK) {
    size_t seg = (segment_size == 0 || segment_size > len - off) ? len - off : segment_size;
    struct pbuf *p = chain_alloc(seg, node_size, 0);
    if (p == NULL) {
      return ERR_MEM;
    }
    chain_fill(p, src + off, seg);
    off += seg;
    f->delivered += seg;
    if (f->pcb.recv == NULL) {  // lwIP's default handler acknowledges and frees
      f->acked += seg;
      pbuf_free(p);
      continue;
    }
    r = hand_over(f, p);
  }
  return r;
}

err_t fake_tcp_deliver(struct tcp_pcb *pcb, const void *bytes, size_t len, size_t segment_size) {
  return deliver_segments(pcb, bytes, len, segment_size, 0);
}

err_t fake_tcp_deliver_chain(struct tcp_pcb *pcb, const void *bytes, size_t len,
                             size_t segment_size, size_t node_size) {
  return deliver_segments(pcb, bytes, len, segment_size, node_size);
}

err_t fake_tcp_redeliver_held(struct tcp_pcb *pcb) {
  fake_pcb_t *f = peer_pcb(pcb, "fake_tcp_redeliver_held");
  if (f == NULL || f->held == NULL || f->life != LIFE_LIVE || f->pcb.recv == NULL) {
    return ERR_OK;
  }
  struct pbuf *p = f->held;
  f->held = NULL;
  node_of(p)->held = 0;
  return hand_over(f, p);
}

size_t fake_tcp_held_bytes(const struct tcp_pcb *pcb) {
  const fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  return (f != NULL && f->held != NULL) ? f->held->tot_len : 0;
}

void fake_tcp_peer_close(struct tcp_pcb *pcb) {
  fake_pcb_t *f = peer_pcb(pcb, "fake_tcp_peer_close");
  if (f == NULL || f->life != LIFE_LIVE || f->pcb.recv == NULL) {
    return;
  }
  err_t r = f->pcb.recv(f->pcb.callback_arg, &f->pcb, NULL, ERR_OK);
  check_callback_result(f, r, "recv(FIN)");
}

void fake_tcp_fail_next_write(err_t err, unsigned count) {
  s_write_fail_err = err;
  s_write_fail_count = count;
}
void fake_tcp_fail_write_number(unsigned n, err_t err) {
  s_write_fail_number = n;
  s_write_fail_number_err = err;
}
void fake_tcp_fail_next_output(err_t err, unsigned count) {
  s_output_fail_err = err;
  s_output_fail_count = count;
}
void fake_tcp_fail_next_close(err_t err, unsigned count) {
  s_close_fail_err = err;
  s_close_fail_count = count;
}

size_t fake_tcp_written_len(const struct tcp_pcb *pcb) {
  const fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  return f == NULL ? 0 : f->wlen;
}

size_t fake_tcp_take_written(struct tcp_pcb *pcb, uint8_t *out, size_t cap) {
  fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  if (f == NULL) {
    return 0;
  }
  size_t n = f->wlen < cap ? f->wlen : cap;
  if (n != 0) {
    memcpy(out, f->wbuf, n);
    memmove(f->wbuf, f->wbuf + n, f->wlen - n);
  }
  f->wlen -= n;
  if (f->wlen == 0) {
    f->queued_writes = 0;
  }
  return n;
}

unsigned fake_tcp_write_calls(const struct tcp_pcb *pcb) {
  const fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  return f == NULL ? 0 : f->write_calls;
}
unsigned fake_tcp_output_calls(const struct tcp_pcb *pcb) {
  const fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  return f == NULL ? 0 : f->output_calls;
}
unsigned fake_tcp_acked_window(const struct tcp_pcb *pcb) {
  const fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  return f == NULL ? 0 : (unsigned)f->acked;
}
unsigned fake_tcp_unacked_delivered(const struct tcp_pcb *pcb) {
  const fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  return (f == NULL || f->acked > f->delivered) ? 0 : (unsigned)(f->delivered - f->acked);
}
int fake_tcp_prio(const struct tcp_pcb *pcb) {
  const fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  return f == NULL ? 0 : f->pcb.prio;
}
int fake_tcp_closed(const struct tcp_pcb *pcb) {
  const fake_pcb_t *f = pcb != NULL ? pcb_of(pcb) : NULL;
  return f != NULL && (f->life == LIFE_CLOSED || f->life == LIFE_ABORTED);
}

// ---------------------------------------------------------------------------------------------
// udp

static fake_udp_t *udp_of(const struct udp_pcb *pcb) {
  const char *c = (const char *)pcb;
  const char *base = (const char *)s_udps;
  if (c < base || c >= base + sizeof s_udps || (size_t)(c - base) % sizeof(fake_udp_t) != 0) {
    return NULL;
  }
  return (fake_udp_t *)(void *)(uintptr_t)c;
}

static fake_udp_t *use_udp(struct udp_pcb *pcb, const char *fn) {
  check_thread();
  fake_udp_t *u = pcb != NULL ? udp_of(pcb) : NULL;
  if (u == NULL || !u->live) {
    char what[120];
    snprintf(what, sizeof what, "%s on a NULL, foreign or removed udp pcb", fn);
    fail(what);
    return NULL;
  }
  return u;
}

struct udp_pcb *udp_new(void) {
  check_thread();
  for (unsigned i = 0; i < FAKE_UDP_SLOTS; ++i) {
    s_udp_cursor = (s_udp_cursor + 1u) % FAKE_UDP_SLOTS;
    fake_udp_t *u = &s_udps[s_udp_cursor];
    if (!u->live) {
      memset(u, 0, sizeof *u);
      u->live = 1;
      u->pcb.fake_slot = (int)s_udp_cursor;
      return &u->pcb;
    }
  }
  return NULL;
}

void udp_recv(struct udp_pcb *pcb, udp_recv_fn recv, void *recv_arg) {
  fake_udp_t *u = use_udp(pcb, "udp_recv");
  if (u != NULL) {
    u->pcb.recv = recv;
    u->pcb.recv_arg = recv_arg;
  }
}

err_t udp_bind(struct udp_pcb *pcb, const ip_addr_t *ipaddr, u16_t port) {
  (void)ipaddr;
  (void)port;
  return use_udp(pcb, "udp_bind") != NULL ? ERR_OK : ERR_ARG;
}

err_t udp_sendto(struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *dst_ip, u16_t dst_port) {
  if (use_udp(pcb, "udp_sendto") == NULL) {
    return ERR_ARG;
  }
  if (s_udp_fail_count != 0) {
    --s_udp_fail_count;
    return s_udp_fail_err;
  }
  fake_node_t *n = p != NULL ? node_of(p) : NULL;
  if (n == NULL || !n->in_use) {
    fail("udp_sendto of a pbuf that was freed");
    return ERR_ARG;
  }
  if (p->tot_len > FAKE_UDP_MAX_LEN) {
    return ERR_MEM;
  }
  if (s_dgram_count == FAKE_UDP_QUEUE) {
    fail("fake udp queue overflow: a test must drain with fake_udp_take_sent()");
    return ERR_MEM;
  }
  fake_dgram_t *d = &s_dgrams[(s_dgram_head + s_dgram_count) % FAKE_UDP_QUEUE];
  d->len = pbuf_copy_partial(p, d->data, p->tot_len, 0);
  d->to = *dst_ip;
  d->port = dst_port;
  ++s_dgram_count;
  return ERR_OK;
}

void udp_remove(struct udp_pcb *pcb) {
  fake_udp_t *u = use_udp(pcb, "udp_remove");
  if (u != NULL) {
    u->live = 0;
  }
}

void fake_udp_fail_next_send(err_t err, unsigned count) {
  s_udp_fail_err = err;
  s_udp_fail_count = count;
}

size_t fake_udp_take_sent(uint8_t *out, size_t cap, ip4_addr_t *to, uint16_t *port) {
  if (s_dgram_count == 0) {
    return 0;
  }
  fake_dgram_t *d = &s_dgrams[s_dgram_head];
  size_t n = d->len < cap ? d->len : cap;
  memcpy(out, d->data, n);
  if (to != NULL) {
    *to = d->to;
  }
  if (port != NULL) {
    *port = d->port;
  }
  s_dgram_head = (s_dgram_head + 1u) % FAKE_UDP_QUEUE;
  --s_dgram_count;
  return n;
}

void fake_udp_deliver(const void *bytes, size_t len, ip4_addr_t from, uint16_t port) {
  check_thread();
  for (unsigned i = 0; i < FAKE_UDP_SLOTS; ++i) {
    fake_udp_t *u = &s_udps[i];
    if (!u->live || u->pcb.recv == NULL) {
      continue;
    }
    struct pbuf *p = chain_alloc(len, 0, 0);
    if (p == NULL) {
      return;
    }
    chain_fill(p, bytes, len);
    u->pcb.recv(u->pcb.recv_arg, &u->pcb, p, &from, port);  // the client frees p
    return;
  }
}
