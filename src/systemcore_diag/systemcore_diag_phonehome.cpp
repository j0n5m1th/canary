// The UDP "LLPhoneHome" discovery client (port 5808): the only source found for the Systemcore's
// wlan0/eth0 addresses, after every NT4 channel came up empty (systemcore_diag_protocol.h has the
// reply's format). Simple enough not to need a state machine: one datagram out, one in, on a timer.
// Cold code, so it is its own flash-resident object; the Hub client calls it from its poll.
//
// The addresses belong to the Systemcore session they were answered in (network/systemcore_session.h):
// nothing is shown from an earlier session, so the radio client never derives an address from a
// Systemcore the Board has left, and the first query of a new session goes out within 100 ms (the Hub client's poll calls this that often).

#include "systemcore_diag_phonehome.h"

#include <cstdio>
#include <cstring>

#include "pico/stdlib.h"

#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/udp.h"

#include "network/systemcore_session.h"
#include "nt4/networktables_ws.h"
#include "robot_contact/robot_contact.h"
#include "systemcore_diag_client.h"
#include "systemcore_diag_protocol.h"
#include "systemcore_diag_schedule.h"

namespace {

#define PHONEHOME_PORT 5808
#define PHONEHOME_QUERY "LLPhoneHome"
#define PHONEHOME_REPLY_MAX 512

struct udp_pcb *s_pcb;
absolute_time_t s_next_send_at;
uint32_t s_polled_session;  // the session the schedule was last set for
char s_wlan0_ip[32];
char s_eth0_ip[32];
bool s_have_wlan0_ip;
bool s_have_eth0_ip;
systemcore_session::Stamp s_answered_in;  // the session the addresses above came from

void recv(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *addr, u16_t port) {
  (void)arg;
  (void)pcb;
  (void)port;
  if (p == nullptr) {
    return;
  }
  // Only the NT4 server the query went to may answer: anything else on the link could otherwise
  // plant s_eth0_ip, which steers the radio client's HTTP fetch.
  ip4_addr_t server_addr;
  if (addr == nullptr || ip4addr_aton(nt4_server_ip(), &server_addr) != 1 ||
      !systemcore_diag_schedule::phonehome_reply_source_ok(ip4_addr_get_u32(ip_2_ip4(addr)),
                                                           ip4_addr_get_u32(&server_addr))) {
    pbuf_free(p);
    return;
  }
  char reply[PHONEHOME_REPLY_MAX];
  const u16_t copy_len = p->tot_len < sizeof(reply) ? p->tot_len : (u16_t)sizeof(reply);
  pbuf_copy_partial(p, reply, copy_len, 0);
  pbuf_free(p);

  if (!s_answered_in.valid()) {  // the first answer of this session: nothing older stays
    s_have_wlan0_ip = false;
    s_have_eth0_ip = false;
  }
  if (systemcore_diag_parse_phonehome_address(reply, copy_len, "wlan0", s_wlan0_ip,
                                              sizeof(s_wlan0_ip))) {
    s_have_wlan0_ip = true;
  }
  if (systemcore_diag_parse_phonehome_address(reply, copy_len, "eth0", s_eth0_ip,
                                              sizeof(s_eth0_ip))) {
    s_have_eth0_ip = true;
  }
  s_answered_in.take();
}

}  // namespace

void systemcore_diag_phonehome_init() {
  s_pcb = nullptr;  // a world that started over holds no pcb
  s_answered_in.drop();
  s_have_wlan0_ip = false;
  s_have_eth0_ip = false;
  s_polled_session = 0;
  s_next_send_at = get_absolute_time();
}

void systemcore_diag_phonehome_poll() {
  // Only a session has a Systemcore to ask; a new one is asked as soon as it is polled.
  const uint32_t session = nt4_session_id();
  if (session == 0) {
    s_polled_session = 0;
    return;
  }
  if (session != s_polled_session) {
    s_polled_session = session;
    s_next_send_at = get_absolute_time();
  }
  // The robot is enabled: no query goes to it (the next one is due the moment the lock lifts).
  if (!robot_contact::may_contact_robot()) {
    return;
  }
  if (!systemcore_diag_schedule::deadline_due(
          absolute_time_diff_us(get_absolute_time(), s_next_send_at))) {
    return;
  }
  s_next_send_at = make_timeout_time_ms(systemcore_diag_schedule::kPhonehomeIntervalMs);

  if (s_pcb == nullptr) {
    s_pcb = udp_new();
    if (s_pcb == nullptr) {
      return;
    }
    udp_recv(s_pcb, recv, nullptr);
  }

  ip4_addr_t server_addr;
  if (ip4addr_aton(nt4_server_ip(), &server_addr) != 1) {
    return;
  }
  struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, sizeof(PHONEHOME_QUERY) - 1, PBUF_RAM);
  if (p == nullptr) {
    return;
  }
  memcpy(p->payload, PHONEHOME_QUERY, sizeof(PHONEHOME_QUERY) - 1);
  udp_sendto(s_pcb, p, (const ip_addr_t *)&server_addr, PHONEHOME_PORT);
  pbuf_free(p);
}

// --- The phonehome-derived network addresses ---

bool systemcore_diag_phonehome_have_wlan0_ip() {
  return s_have_wlan0_ip && s_answered_in.valid();
}

bool systemcore_diag_phonehome_have_eth0_ip() {
  return s_have_eth0_ip && s_answered_in.valid();
}

bool systemcore_diag_provide_wifi_ip(char *out, size_t out_size) {
  if (!systemcore_diag_phonehome_have_wlan0_ip()) {
    return false;
  }
  snprintf(out, out_size, "%s", s_wlan0_ip);
  return true;
}

bool systemcore_diag_provide_eth_ip(char *out, size_t out_size) {
  if (!systemcore_diag_phonehome_have_eth0_ip()) {
    return false;
  }
  snprintf(out, out_size, "%s", s_eth0_ip);
  return true;
}
