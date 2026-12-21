# The Board is a USB Ethernet adapter

The Board plugs into the Systemcore (or a PC) with one USB cable and presents itself as a network adapter (RNDIS and CDC-ECM), not as a serial, HID or vendor-specific device. Everything it needs then arrives over ordinary network protocols: NetworkTables, HTTP, the Hub, the camera streams and the radio's status. The Board runs its own DHCP server and tries a short list of fixed address candidates in turn (`src/network/network_candidates.cpp`), so the Systemcore needs no configuration to support it.

The reason is reach: a network link is the simplest way to get the most data and flexibility with nothing installed on the Systemcore, and the Board stays a plain client of services the Systemcore already runs. The costs are a TCP/IP stack on a small chip (lwIP), a USB descriptor order that Windows is strict about (RNDIS must be configuration #1), a hot-plug limitation (the Systemcore assigns a USB interface's address only once, at boot), and the main loop's duty to service USB and lwIP continuously (see ADR 0011).

A serial or HID device would be simpler to bring up but would need host software on the Systemcore for every kind of data. This is why shared code may assume a reachable network, and why `src/network/usb_netif.cpp` is the one place frames move between TinyUSB and lwIP.
