# One WebSocket session under both NT4 clients

**Status: accepted and built** in `src/ws_session/`. `networktables_ws.c` (the Robot program's
connection) and `systemcore_diag_client.cpp` (the Hub's) both run on it. Tested on the host in
`tests/netglue/test_ws_session.c` against a scripted peer; not yet run on a real Systemcore (see
[ROADMAP.md](../../ROADMAP.md)).

Everything after the TCP open sequence is the same job in both clients: copy the incoming pbuf chain
into the client's buffer and acknowledge it, apply the buffer-full and oversized-frame rules, drain
frames, answer pings with a pong that is queued and retried when the send buffer is full, log and
honor a close frame, and time out a silent connection. Each client used to keep its own copy, and
the copies had drifted (the pong retry time, the 125-byte guard on a ping payload, the log for a
fragmented frame, the close reasons). Sharing only the single-frame build and parse (`ws_frame.c`)
had not stopped that, because the drift was in the policy around the frames.

We put that policy in one **WebSocket session**, one instance per connection:

- It owns the receive path in both phases: the pbuf copy, `tcp_recved`, the buffer-full and skip
  rules, the frame loop, ping and pong, close handling and the read timeout. It finds the end of the
  HTTP head itself and hands the complete head to the client's `accept_upgrade(head)`, which answers
  yes or no.
- The client supplies its own receive buffer (8192 bytes for the Robot program's connection, 1536
  for the Hub's; both connections are live at once, so they cannot share one), a text handler and a
  binary handler. A payload pointer is valid only during the call.
- Sending goes through an injected send function. The real lwIP send and a test fake are two
  adapters, so the pong and skip rules are tested once, against a scripted peer.
- A send the TCP send buffer refuses (`ERR_MEM`) is owed and retried, never a reason to close; only
  a hard error closes. The client names each send by a kind (a bit), the session keeps the bits
  (never a payload) and calls the client's `resend` op after `WS_SESSION_SEND_RETRY_MS`, so the
  client rebuilds what it still wants sent. Before the session, the Hub closed (and reconnected into
  the same pressure) on every refused send except its ping.
- Decoding an oversized binary frame record by record (so one bad record costs only itself) is an
  opt-in that only the Robot program's connection turns on; the Hub skips an oversized frame whole.
- Where the old copies differed without a reason, the session follows the Robot program's
  connection.
- It lives in its own directory, not under `src/nt4`, so the Hub client does not depend on the NT4
  code. `ws_session.c` is SRAM-resident because it sits on the `nt4_poll()` and receive paths; the
  owed-send handling is in the flash-resident `ws_session_owed.c`. The session's clock is a
  `uint32_t` microsecond count (`time_us_32()`), which spares the 64-bit division
  `to_ms_since_boot()` would cost on the hot poll path.

## Why this does not reverse ADR 0002

ADR 0002 keeps the TCP open sequence per client because its invariants differ per client and the
parts that do not are already shared in `lwip_tcp_close.h` and `network/tcp_queue.h`. The session
starts after the connection is open and leaves that sequence alone. The frame machinery is the
opposite case: its invariants are identical, and a shared module hides them behind a small interface
(two handlers, a send function, a buffer).

## Considered options

- Sharing only the frame parser and builders: rejected as the whole answer, because the drifting
  parts are the policy around the frames, not the frames.
- One shared receive buffer: rejected because both connections are live at once, and it would add
  RAM or force one to wait for the other.
- Leaving the streaming mode in the Robot program's client: rejected because it needs the same skip
  counters and `tcp_recved` accounting as the whole-frame skip, which would then be kept in two
  places.

## Still open

The NT4 path is fuzzed through the session (`fuzz_nt4_stream`); the Hub path has no fuzz harness of
its own. A run on a real Systemcore (connect, hub readouts, a reconnect) is listed in the roadmap.
