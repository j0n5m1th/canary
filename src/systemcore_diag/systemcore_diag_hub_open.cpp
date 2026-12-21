// The once-per-connection sends of the Hub link: the HTTP upgrade request and the burst of core
// subscribes, the sends the session keeps owed under ERR_MEM (ws_session.h). Cold, so a flash-resident
// file of their own beside the SRAM-resident systemcore_diag_client.cpp (as systemcore_diag_phonehome.cpp
// is); hub_link.h declares them.
#include <cstdint>

#include "debug_log.h"
#include "hub_link.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_handshake.h"
#include "systemcore_diag_protocol.h"

namespace {

// The next core topic to send, so a burst refused part way resumes there: a topic the hub accepted is
// never sent twice.
size_t s_core_cursor;

}  // namespace

namespace hub_link {

err_t send_upgrade_request() {
  char req[512];
  const size_t req_len =
      nt4_build_upgrade_request("systemcore_diag", nt4_server_ip(), kPort, req, sizeof(req));
  return req_len != 0 ? send_raw(req, req_len) : static_cast<err_t>(ERR_VAL);
}

err_t send_core_subscribes(bool from_start) {
  if (from_start) {
    s_core_cursor = 0;
    debug_log_linef("[SystemcoreDiag] hub WS handshake OK, subscribing %d topics\n",
                    (int)SYSDIAG_CORE_TOPIC_COUNT);
  }
  for (; s_core_cursor < SYSDIAG_CORE_TOPIC_COUNT; ++s_core_cursor) {
    const err_t err = send_subscribe(kSystemcoreDiagTopicNames + s_core_cursor, 1,
                                     (uint32_t)(s_core_cursor + 1), "{}");
    if (err != ERR_OK) {
      return err;
    }
  }
  return ERR_OK;
}

}  // namespace hub_link
