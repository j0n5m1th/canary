# What gets polled, and when

How a widget on screen turns into traffic to the Systemcore, and what holds that traffic back. Read this
before changing a provider, a demand group or an HTTP client. Terms (**Wanted**, **Exchange**, **HTTP poller**,
**Robot-contact lock**, **Demand group**) are in [CONTEXT.md](../../CONTEXT.md).

## The path

Nothing is polled for a page that is not up. A widget that reads Systemcore data does it through a provider
function it polls every main-loop pass, wired to the widget by `src/pages/page_registry.cpp`. Each client owns
the Providers of its own readings: the Hub's in `src/systemcore_diag/systemcore_diag_providers.cpp`, and the
HTTP clients' in their own files (`hwmon_client.cpp`, `wifi_ap_client.cpp`, `radio_client.cpp`). The read itself
is what asks for the data:

| The provider reads | It asks | Which keeps alive | Who then talks to the Systemcore |
| --- | --- | --- | --- |
| power, IO link, CAN faults, IMU, network, CAN fps, robot, console, motor-controller or CANivore values | nothing by hand: the read of an on-demand topic (`read_topic()` in `systemcore_diag_providers.cpp`; never inside the getters, [ADR 0019](../adr/0019-providers-claim-wanted-not-the-getters.md)) asks for `systemcore_diag_topic_group(topic)`, the mapping the subscriber uses, even before the topic is announced | that **Demand group** for 5 s (`hub_demand::kWantedForMs`) | `hub_demand::Demand::step()`, called from `hub_demand_poll()` in `systemcore_diag_client.cpp`: one hub subscribe per topic, 110 ms apart |
| the Wi-Fi AP page (`wifi_ap_provide_summary`) | `wifi_ap_client_want()` | the HTTP poller for 10 s | `wifi_ap_client_poll()`, called through `systemcore_clients::poll()` |
| the USB or I2C status (`hwmon_provide_usb_status`, `hwmon_provide_i2c_status`) | `hwmon_client_want()` | the HTTP poller for 10 s | `hwmon_client_poll()`, called through `systemcore_clients::poll()` |
| a radio value | `radio_client` wants, in each `radio_provide_*` | the HTTP poller for 5 s; a reading not asked about for longer is dropped | `radio_client_poll()`, called through `systemcore_clients::poll()` |
| (nothing: the package check is always wanted) | none | every 15 s, whether or not anything reads it | `pkg_version_client_poll()`, called through `systemcore_clients::poll()` |
| the core topics (the Overview, System and Factory pages) | none | the whole hub session | subscribed once when the hub link opens |

A group or an HTTP source that is no longer asked for is let go after its grace period: the hub group is
unsubscribed, the HTTP source starts no new Exchange but keeps its last reading on screen (except the radio, which drops it).

## Adding a Systemcore client

The Systemcore clients are listed once, in `src/systemcore_clients/systemcore_clients.def`: an
X-macro list, one line per client. `systemcore_clients.h` expands it into direct `<name>_init()` and
`<name>_poll()` calls, so the main loop reads no table. `boot_sequence.cpp` calls
`systemcore_clients::init()` and the main loop calls `systemcore_clients::poll()`. The list is
therefore the poll order, and also the set whose `init()` starts every client from no reading
([ADR 0018](../adr/0018-systemcore-readings-belong-to-one-session.md): the readings are `Stamp`s, so
nothing else is wired for a session ending). To add a client:

1. Write `<name>_client_init()` and `<name>_client_poll()`; a client that talks HTTP is a constant `HttpPollerClient`
   and an `HttpPoller` (`src/network/http_poller.h`), and holds what it reads in a `systemcore_session::Stamp`.
2. Add one line to `systemcore_clients.def`. `tests/scripts/test_systemcore_clients_listed.py` fails when a source file defines an
   `HttpPoller` whose client is not listed, or when `boot_sequence.cpp` or `main.cpp` calls a listed client by hand.
3. Put the client's Providers in the client's own file and wire them in `src/pages/page_kinds.def`; each calls the
   client's `want()` ([ADR 0019](../adr/0019-providers-claim-wanted-not-the-getters.md) is the Hub's rule for
   topics, this is the HTTP clients' same idea).
4. Add a row to the tables here.

The Hub's alerts subscription and package-alert publisher still call each other (`systemcore_diag_alerts.cpp` asks
`systemcore_diag_pkg_alert_apply_local()` to keep the board's own alert through the sweep, and the publisher waits
for `hub_alerts::swept()`); that is one lifecycle, the alert snapshot, split across two flash objects for size, so
it stays.

## What holds traffic back

Every HTTP Exchange goes through `HttpPoller` (`src/network/http_poller.h`), which applies the same rules to
every HTTP client: the source is **Wanted**, its pacing gap has passed, the NT4 link is up, and the
**Robot-contact lock** is off (the robot is not enabled: `robot_contact::may_contact_robot()`, the one gate in
`src/robot_contact/robot_contact.h`, asked here once for every HTTP client). An Exchange already running is never
cut short by the lock or by a lapsed ask; it ends at its timeout, or when the NT4 link drops.

The poller also writes the request and logs the transport failure, so a client keeps only its
service's particulars:

- `prepare()` picks the address (`http_poller_systemcore_host()` for the three that talk to the
  Systemcore; the radio computes its own).
- `path()` names the path.
- `extra_headers` adds header lines after `Host:` (only the radio sends any).
- `http_poller_build_request()` writes the rest: `GET <path> HTTP/1.1`, `Host: <address>` (with
  `:<port>` unless the port is 80, RFC 7230 5.4) and `Connection: close`. The Host rule is the same
  for every client, so the Wi-Fi AP and hwmon requests send `Host: <address>:4800` and `:4802`.

Both the request builder and the failure log live in `http_request.cpp` (flash), not in the
SRAM-resident poller and `http_get.cpp`. `kTcpError`, `kRefused` and `kRecvError` are logged once,
for every client, as `[HttpPoller] port <n>: tcp_err <code>` before `on_done()` hears of them. The
line names a client by its port:

| Port | Client |
| --- | --- |
| 80 | radio |
| 4800 | Wi-Fi AP (diagnostics service) |
| 4802 | hwmon |
| 5804 | package version |

What counts as a good Exchange stays in each client's `on_done()`, on purpose: wifi_ap and hwmon accept
`kPeerClosed` only, the radio also parses a `kTruncated` or `kStopped` body, and the package check reads
`kRefused` and a non-2xx answer as "absent".

Underneath, `HttpGet` (`src/network/http_get.h`) reads the response head with the firmware's one head
reader (`src/network/http_response_head.h`). The reader finds the status code, Content-Length,
whether a Transfer-Encoding other than identity frames the body, and the end of headers. It keeps no
line buffer. A client sees body bytes only, and no client checks a status or skips headers.

How an answer ends:

| Answer | Result |
| --- | --- |
| not 2xx, or not HTTP/1.x | `kHttpError` (the status code is `err`), before any body byte is delivered |
| a close before the head ended, or before Content-Length bytes arrived | `kTruncated` |
| a close after a chunked (non-identity Transfer-Encoding) body | `kTruncated`: it is never decoded and never claimed whole. Its framing reaches `on_data`; the radio client reads through it on purpose, the others act on `kPeerClosed` only |
| a whole, successful answer | `kPeerClosed` |

The package check treats a non-2xx answer (`kHttpError` with a status) like a refused connection,
"not the package". `kHttpError` with status 0 (bytes that are not HTTP) changes nothing.

Any 2xx counts as an answer. The reader matches `HTTP/1.` case-sensitively and saturates an oversized
Content-Length rather than rejecting it. `log_fetch` keeps its own pcb (ADR 0002) but parses its
buffered head with the same reader.

The hub is different: its connection and its core and alerts subscriptions are traffic the protocol already
owes, so the lock does not hold them back. Only the HTTP clients, the phone-home query and the package-alert
publish wait for the lock.

Both kinds of ask are the same **Wanted** claim (`src/network/wanted.h`), folded once per poll so a stale deadline
never ages into the future.

## What survives losing the Systemcore

A **Systemcore session** is one open NT4 link (`nt4_session_id()`). Everything a client has read from the
Systemcore is held in a `systemcore_session::Stamp` (`src/network/systemcore_session.h`) and is shown only
while the session it was read in is the open one. The link dropping, and the Board coming back to the same
Systemcore or, after Candidate rotation, to another, therefore forget it all at once, and no client has a
link-lost callback ([ADR 0018](../adr/0018-systemcore-readings-belong-to-one-session.md)). A new session's
first phone-home query goes out within 100 ms.

| Client | On a session ending | Why |
| --- | --- | --- |
| phone-home (`systemcore_diag_phonehome.cpp`): the wlan0 and eth0 addresses | forgotten | they identify the Systemcore |
| radio (`radio_client`): the last reading, the trip time | forgotten; no request until the new session's phone-home has answered | the radio's address is derived from the eth0 address, so it was the old team's |
| hwmon (`hwmon_client`): the USB and I2C readings | forgotten (they also age out after 12 s within a session) | they describe the old Systemcore's hardware |
| wifi_ap (`wifi_ap_client`): the access point | forgotten | it is the old Systemcore's |
| Hub on-demand groups (`systemcore_diag_providers.cpp`) | invalidated when the hub connection closes (`hub_link::close()`), which an ended session causes | the hub's values are per connection |
| Hub core topics (the Team, Battery and CAN readings of the `Overview`, `System` and `Factory` pages) | kept until the new hub connection delivers its own (a second or so); not blanked | the pages are behind the Connecting splash while the link is down, and the hub's first reply replaces them |
| the alerts table | kept until the next hub snapshot replaces it | what was last known stays on screen, and an empty table would read as "no alerts" |
| the Package alert | kept; `pkg_version_client` checks again as soon as the link is back | the check is always wanted and due at once after a loss, and a transient failure changes nothing |

## Where each piece is tested

| Piece | Test |
| --- | --- |
| the hub link's own traffic: a keepalive ping every 30 s, its pong, a 90 s read timeout and a 10 s upgrade timeout (the last two, the pong rules and the retry of any send the TCP buffer refused belong to the shared WebSocket session, `src/ws_session/`) | `test_hub_client` (the ping interval, its retry, the wiring, every write of the hub's traffic refused with `ERR_MEM` in turn), `test_ws_session` (the session's rules, the owed-send rule included) |
| a group is subscribed once, let go after 5 s, re-subscribed when asked again | `test_hub_demand` (the policy and the stepping: pacing, let-go, an owed topic retried, abort when the link closes), `test_hub_client` (a provider read on the wire) |
| the response head: body only, non-2xx and truncated answers as their own results | `test_http_get` (through the fake lwIP), `test_http_response_head` (the reader), `test_http_poller` (a non-2xx answer is a failed Exchange) |
| the HTTP rules: Wanted, pacing, link, lock, timeout | `test_http_poller`, with `test_hwmon_client`, `test_wifi_ap_client`, `test_pkg_version_client` and `test_radio_client` for each service's own request and parser |
| a status read starts its request beside the hub connection, and not while the lock is on | `test_hub_status_requests` |
| the claim's expiry across the clock wrap | `test_wanted` |
| a session ending forgets the phone-home addresses and the radio, USB hub and Wi-Fi AP readings, and the radio is not polled at an old address | `test_systemcore_session` (the real clients together through the fake lwIP, driven through `systemcore_clients::init()` / `poll()` as the firmware does), with `nt4_session_id()` itself in `test_nt4_ws_lifecycle` |
| every Systemcore client is in the one list, and boot and the main loop use only the list | `tests/scripts/test_systemcore_clients_listed.py` |
| the hwmon and Wi-Fi AP Providers: they want their client and show the ports, buses, fault and AP text | `test_hwmon_client`, `test_wifi_ap_client` |
