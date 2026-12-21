# Hub data is demand-driven, one topic at a time

The Board keeps a second, independent NetworkTables connection to the Hub on the Systemcore (port 6810). Apart from the core topics for the Overview, System and Factory pages, which are subscribed for the whole session, each Demand group (power, IO link, CAN fault counters, IMU, network, CAN fps, robot, console, motor-controller banks) is subscribed only while a widget that reads it keeps asking, and let go a few seconds after the last ask. Core topics are subscribed one topic per request, never with a combined or prefix subscription. The Hub client connects only while the main NetworkTables link is up.

The Hub is a shared, undocumented server that the Systemcore's own services depend on, so the Board asks it for as little as it needs and for nothing it does not show. A page's data is "Wanted" by its widgets and costs the Systemcore nothing while the page is not on screen. The connections that only carry traffic the protocol already owes (subscribes, pongs, time pings) are not held back by the Robot-contact lock (ADR 0007).

Who may make a group Wanted, and where, is [ADR 0019](0019-providers-claim-wanted-not-the-getters.md).

The cost is a short delay before a hub reading appears when a page opens (the widget shows `--` until the first value arrives), and the hub client has to track demand per group.
