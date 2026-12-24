# Several Boards on one robot are told apart by a Device ID

A robot may carry several Boards, but nearly every robot carries one, and a robot program written
for one must not have to know that more are possible, or install anything, to drive it.

Each Board has a **Device ID**, derived from the RP2350's factory unique id, so nothing is stored
([ADR 0003](0003-the-board-is-stateless.md)) and it is the same after every boot and reflash, in
whatever USB port. The same unique id gives the Board its own MAC address and its own `/29` subnet
in 172.28.0.0/15, so one host can route to every Board.

On NetworkTables the Robot program writes `/Canary/...` for every Board, and may write
`/Canary/Devices/<id>/...` for one. There is one rule for combining them: a Board's own value, when
not empty, overrides the common one, page requests included. A swipe is the Board's own choice and
lasts until what is asked of it changes. The rules are in [the NT4
API](../nt4-api.md#more-than-one-canary).

A Board publishes about itself under `/Canary/Devices/<id>/Status/`. A **lone** Board, one that has
been connected for 3 s without hearing another's `Status/Info`, also publishes `/Canary/Status/*`
and writes its swipes to `/Canary/ActivePage`, which is the whole interface a one-board robot
program knows. It withdraws them when another Board appears: several would overwrite each other
there. It asks the server to announce the names under `/Canary/Devices/`, without their values, to
know.

A Board's network path is not fixed. A Systemcore with two Boards was seen to rename both adapters
on one boot and only one on the next, and it keeps them powered while it reboots, so a Board that
stayed on the candidate that first connected was stranded. A candidate is therefore released after
30 seconds without a connection.

Two Boards could still derive the same subnet. It is unlikely (about one chance in a few thousand
for four Boards), and the remedy is to use another Board.

**Taking turns.** The Systemcore's bundle service holds one job, so two Boards saving at once lose a
bundle, and a fixed delay cannot cover a save that takes 50 seconds on one Board and three minutes
on another. A Board that wants to save takes its turn by which `Status/SaveWaiting` and
`Status/Saving` topics exist, under the names it already hears.

## Considered options

- **Names stored on the Board** ("intake"): rejected by ADR 0003. The Robot program keeps the ids as
  constants, so replacing a dead Board is a one-line change.
- **Indexes instead of ids** (`Boards/0`): an index can only be the order of the ids present, so it
  moves to another Board when one reboots.
- **A library in the Robot program** that finds the Boards: nothing may have to be installed.
- **Status only per Board**: every one-Board robot program would need an id.
- **The newest page request wins**, common or own: a second rule beside the override rule, needing
  server timestamps kept across reconnects.
- **Subscribing to all of `/Canary/`**: each Board would be sent every other Board's values.
