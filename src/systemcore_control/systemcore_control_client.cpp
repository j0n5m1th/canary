#include "lwip_tcp_close.h"
#include "uptime_ms.h"
#include "systemcore_control_client.h"

#include "pico/stdlib.h"
#include "tusb.h"

#include "lwip/err.h"
#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"

#include "alerts/alerts_protocol.h"
#include "debug_log.h"
#include "robot_contact/robot_contact.h"
#include "network/tcp_queue.h"
#include "nt4/networktables_ws.h"
#include "systemcore_diag/systemcore_diag_client.h"

namespace {

using systemcore_control::Command;
using systemcore_control::Failure;
using systemcore_control::State;

constexpr uint16_t kPort = 1740;

systemcore_control::Session s_session;
Command s_command = Command::kRestartRobotCode;
struct tcp_pcb *s_pcb = nullptr;
// Set when close_pcb() had to tcp_abort(): an lwIP callback that did so must return ERR_ABRT.
bool s_pcb_aborted = false;

err_t callback_result() {
  return lwip_tcp_callback_result(s_pcb_aborted);
}

void close_pcb() {
  if (s_pcb != nullptr) {
    s_pcb_aborted = lwip_tcp_release(&s_pcb);
  }
}

err_t on_recv(void *, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
  s_pcb_aborted = false;
  if (p == nullptr) {
    // The Systemcore closed it (it does, about 0.5 s after every connection opens).
    close_pcb();
    s_session.on_closed();
    return callback_result();
  }
  if (err != ERR_OK) {
    pbuf_free(p);
    close_pcb();
    s_session.on_error(Failure::kConnectFailed);
    return callback_result();
  }
  // Whatever it says (its alert snapshot) is of no interest: acknowledge and drop it.
  tcp_recved(pcb, p->tot_len);
  pbuf_free(p);
  return ERR_OK;
}

void on_error(void *, err_t err) {
  debug_log_linef("[Control] tcp_err %d", (int)err);
  // lwIP has already freed the pcb.
  s_pcb = nullptr;
  s_session.on_error(Failure::kConnectFailed);
}

err_t on_connected(void *, struct tcp_pcb *pcb, err_t err) {
  s_pcb_aborted = false;
  if (err != ERR_OK) {
    close_pcb();
    s_session.on_error(Failure::kConnectFailed);
    return callback_result();
  }
  // The greeting and the command go out together, in ONE write, the moment the connection opens: the
  // Systemcore closes it about 0.5 s later whatever we do (see systemcore_control_session.h).
  uint8_t request[systemcore_control::kRequestBytes];
  err_t result = ERR_VAL;
  if (systemcore_control::build_request(alerts_client_hello, s_command, request)) {
    // Queued-or-failed classification: network/tcp_queue.h (the close below flushes the queue too).
    result = tcp_queue_request(pcb, request, sizeof(request));
  }
  if (result != ERR_OK) {
    close_pcb();
    s_session.on_request_write_failed();
    return callback_result();
  }
  s_session.on_request_written(uptime_ms());
  debug_log_linef("[Control] command %d sent with the hello", static_cast<int>(s_command));
  return ERR_OK;
}

}  // namespace

bool systemcore_control_available() {
  return systemcore_diag_hub_open();
}

Failure systemcore_control_request(Command command) {
  // Rejections decided here come back from the call itself; they are recorded as a failed exchange too,
  // so the menu's poll reports them like a mid-exchange one.
  if (s_session.running()) {
    return Failure::kAlreadyRunning;  // the running request is left alone, getter included
  }
  if (command != Command::kRestartRobotCode && command != Command::kReboot) {
    s_session.clear();
    s_session.begin(uptime_ms());
    s_session.on_error(Failure::kUnknownCommand);
    return Failure::kUnknownCommand;
  }
  // Two backstops behind the menu (which does not offer these then), reported to the caller as a
  // failed request: the robot is enabled (or may be), so the board sends it nothing; and a Driver
  // Station is attached, so a connection to port 1740 -- its one slot -- would replace its.
  if (!robot_contact::may_use_port_1740()) {
    s_session.clear();
    s_session.begin(uptime_ms());
    s_session.on_error(Failure::kConnectFailed);
    return Failure::kConnectFailed;
  }
  s_session.clear();
  ip4_addr_t address;
  if (nt4_server_ip()[0] == '\0' || ip4addr_aton(nt4_server_ip(), &address) != 1 || !tud_ready()) {
    // Surfaced as a failed request so the menu can say so.
    s_session.begin(uptime_ms());
    s_session.on_error(Failure::kNoAddress);
    return Failure::kNoAddress;
  }
  s_pcb = tcp_new();
  if (s_pcb == nullptr) {
    s_session.begin(uptime_ms());
    s_session.on_error(Failure::kConnectFailed);
    return Failure::kConnectFailed;
  }
  s_command = command;
  s_session.begin(uptime_ms());
  tcp_arg(s_pcb, nullptr);
  tcp_err(s_pcb, on_error);
  tcp_recv(s_pcb, on_recv);
  if (tcp_connect(s_pcb, reinterpret_cast<const ip_addr_t *>(&address), kPort, on_connected) !=
      ERR_OK) {
    tcp_abort(s_pcb);
    s_pcb = nullptr;
    s_session.on_error(Failure::kConnectFailed);
    return Failure::kConnectFailed;
  }
  debug_log_linef("[Control] request %d to %s:%u", static_cast<int>(command), nt4_server_ip(),
                  static_cast<unsigned>(kPort));
  return Failure::kOk;
}

void systemcore_control_poll() {
  if (!s_session.running()) {
    return;
  }
  if (s_session.tick(uptime_ms())) {
    close_pcb();
    debug_log_linef("[Control] finished: state %d failure %d", static_cast<int>(s_session.state()),
                    static_cast<int>(s_session.failure()));
  }
}

State systemcore_control_state() {
  return s_session.state();
}

Failure systemcore_control_failure() {
  return s_session.failure();
}

void systemcore_control_clear() {
  s_session.clear();
}
