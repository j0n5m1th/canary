# The TCP open sequence stays per client

The raw-lwIP clients (`networktables_ws.c`, `systemcore_diag_client.cpp`, `systemcore_control_client.cpp`, `log_fetch.cpp`, `camera_stream.cpp`, `http_get.cpp`) each repeat about eight lines to open a connection: `tcp_new`, `tcp_arg`/`tcp_err`/`tcp_recv`, set the client's own state, `tcp_connect`, `tcp_abort` on failure. The parts with real invariants are already shared: `lwip_tcp_close.h` owns detach-and-close, the abort fallback and the `ERR_ABRT` callback rule, and `network/tcp_queue.h` owns the queued-versus-failed send classification. A shared open helper would take host, port and three differently typed callbacks, and each client would still set its own state and parser around it, so its interface would be about as large as the lines it replaces. We keep the open sequence in each client.

## Considered options

- A pcb-lifetime module under the HTTP layer that owns open, connect, error, abort and release: rejected because the release and abort rules it would own are already in `lwip_tcp_close.h`, and what remains is too thin to be a deep module.
- Widening `http_get` to cover the streaming and chained clients: rejected for the reasons recorded in `network/http_get.h` (camera never ends, log fetch needs back-pressure and chained requests).
