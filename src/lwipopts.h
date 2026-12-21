/*
 * lwIP configuration for the USB Ethernet virtual NIC.
 *
 * A polled NO_SYS stack. BSD sockets require a tcpip thread and working
 * sys_arch primitives, which this firmware does not provide.
 */
#ifndef __LWIPOPTS_H__
#define __LWIPOPTS_H__

#define NO_SYS 1
#define SYS_LIGHTWEIGHT_PROT 0
#define MEM_ALIGNMENT 4
#define LWIP_CALLBACK_API 1
#define LWIP_RAW 0
#define LWIP_NETCONN 0
#define LWIP_SOCKET 0
#define LWIP_DHCP 0
#define LWIP_DHCP_DOES_ACD_CHECK 0
#define LWIP_AUTOIP 0
#define LWIP_ACD 0
#define LWIP_ICMP 1
#define LWIP_UDP 1
#define LWIP_TCP 1
#define LWIP_IPV4 1
#define LWIP_IPV6 0
#define ETH_PAD_SIZE 0
#define LWIP_IP_ACCEPT_UDP_PORT(p) ((p) == PP_NTOHS(67))

#define TCP_MSS (1500 - 20 - 20)
#define TCP_SND_BUF (4 * TCP_MSS)
#define TCP_SND_QUEUELEN 32
#define TCP_WND (4 * TCP_MSS)
#define MEM_SIZE (8 * 1024)
#define MEMP_NUM_TCP_SEG 32
// Nine TCP clients (NT4, hub, camera, radio, hwmon, wifi_ap, pkg_version, log_fetch,
// systemcore_control) plus one closing. The firmware never listens.
#define MEMP_NUM_TCP_PCB 10
#define MEMP_NUM_TCP_PCB_LISTEN 1
// The USB link is point to point with a 1500-byte MTU and TCP_MSS fits it: nothing fragments.
#define IP_REASSEMBLY 0
#define IP_FRAG 0
#define MEMP_NUM_PBUF 32

#define ETHARP_SUPPORT_STATIC_ENTRIES 1
#define LWIP_SINGLE_NETIF 1
// Matches RECEIVED_FRAME_RING_SIZE (8) in network/usb_netif.cpp: every received
// USB-Ethernet frame sits in one PBUF_POOL pbuf from tud_network_recv_cb()
// until service_traffic() hands it to lwIP, and lwIP can hold some longer
// (e.g. TCP's out-of-order queue). At 4 the pool could run dry with the
// ring only half full; tud_network_recv_cb() refuses (drops) a frame
// when that happens instead of wedging the receive path, but a pool that
// fits the ring makes the drop rarer. ~1.5 KB each.
#define PBUF_POOL_SIZE 8
#define LWIP_MULTICAST_PING 1
#define LWIP_BROADCAST_PING 1
#define LWIP_IPV6_MLD 0
#define LWIP_IPV6_SEND_ROUTER_SOLICIT 0

#endif
