#include "boot_sequence.h"

#include "pico/stdlib.h"
#include "lvgl.h"

#include "bsp/board_api.h"
#include "pico/unique_id.h"
#include "tusb.h"

#include "dhserver.h"
#include "dnserver.h"
#include "nt4/nt4_topics.h"
#include "lwip/netif.h"
#include "board/board.h"
#include "board/sys_clock.h"
#include "boot_trace.h"

// This file's number in a release image's boot-trace codes (see boot_trace.h).
#define BOOT_TRACE_FILE_ID 4
#include "bootsel/bootsel_trigger.h"
#include "log_store/log_export.h"
#include "log_store/log_fetch.h"
#include "log_store/log_sink.h"
#include "log_store/log_store.h"
#include "robot_contact/robot_contact.h"
#include "accent/accent_color_feed.h"
#include "orientation/render_orientation_feed.h"
#include "debug_log.h"
#include "debug_log_udp.h"
#include "identity/device_identity.h"
#include "network/network_candidates.h"
#include "network/usb_netif.h"
#include "camera/camera_pages.h"
#include "canary_nt4/nt4_canary_publishers.h"
#include "pages/excluded_pages_feed.h"
#include "pages/page_loader.h"
#include "pages/page_manager.h"
#include "pages/page_registry.h"
#include "systemcore_clients/systemcore_clients.h"
#include "widgets/lv_theme_canary.h"

// The DHCP server's leases and settings; set_up_identity() fills in the addresses, which are this
// Board's own.
static dhcp_entry_t entries[] = {
    {{0}, {0}, 24 * 60 * 60},
    {{0}, {0}, 24 * 60 * 60},
    {{0}, {0}, 24 * 60 * 60},
};

static dhcp_config_t dhcp_config = {.router = INIT_IP4(0, 0, 0, 0),
                                    .port = 67,
                                    .dns = INIT_IP4(0, 0, 0, 0),
                                    "canary",
                                    TU_ARRAY_SIZE(entries),
                                    entries};

extern uint8_t tud_network_mac_address[6];

// Which Board this is (identity/device_identity.h), from the RP2350's unique id: the topics it
// answers to, its MAC and its subnet. Before USB starts, which hands the host the MAC.
static void set_up_identity() {
  pico_unique_board_id_t raw;
  pico_get_unique_board_id(&raw);
  static_assert(sizeof(raw.id) == DEVICE_RAW_ID_BYTES, "the unique id is 8 bytes");
  device_identity_init(raw.id);
  device_mac(tud_network_mac_address);

  uint8_t subnet[4];
  device_link_subnet(subnet);
  network_candidates_set_link_subnet(subnet);
  IP4_ADDR(&dhcp_config.dns, subnet[0], subnet[1], subnet[2], subnet[3] + 1);
  for (size_t i = 0; i < TU_ARRAY_SIZE(entries); ++i) {
    IP4_ADDR(&entries[i].addr, subnet[0], subnet[1], subnet[2], subnet[3] + 2 + i);
  }
}

// Clocks, boot trace, the saved-logs store, USB, lwIP, the DHCP and DNS servers and the NT4
// client's first server address: everything up to the board and the display.
void boot_network(uint32_t (*debug_log_clock)(), uint32_t (*lvgl_tick)()) {
  // TinyUSB's board_init() is deliberately never called: it hangs on this board, and nothing here
  // needs it. See docs/internals/gotchas.md#never-name-a-c-function-board_init.
  apply_sys_clock();
  // First: recover the previous boot's hang checkpoint and arm the watchdog (boot_trace.h).
  boot_trace_init();

  stdio_init_all();
  // Clocks first: a line logged before this stamps dashes (debug_log.h), so anything new that
  // starts logging above this point is visibly one in a capture.
  debug_log_set_clock(debug_log_clock);
  nt4_topics_set_clock(debug_log_clock);
  set_up_identity();

  // The saved-logs store is scanned before USB starts, so a board told to export (the System
  // menu's Export logs row sets a one-shot marker) comes up as a drive, not a network adapter.
  log_store_init();
  if (log_export_take_boot_request()) {
    log_export_run(lvgl_tick);
  }
  // A MicroSD card takes over the saved logs (log_sink.h); probed after the export check because
  // the export drive serves the flash store only.
  log_sink_init_card();

  tusb_rhport_init_t dev_init = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_AUTO};
  tusb_init(BOARD_TUD_RHPORT, &dev_init);
  boot_trace_mark("tusb_init done");

  if (board_init_after_tusb) {
    board_init_after_tusb();
  }

  debug_log_uart_printf("[main] starting canary %s\n", device_id());
  init_lwip();
  debug_log_uart_printf("[main] lwIP initialized\n");
  while (!netif_is_up(canary_usb_netif())) {
    sleep_ms(10);
  }
  debug_log_uart_printf("[main] USB ethernet interface is up\n");
  boot_trace_mark("lwIP ready");
  while (dhserv_init(&dhcp_config) != ERR_OK) {
    debug_log_uart_printf("[main] DHCP server init retry\n");
    sleep_ms(100);
  }
  debug_log_uart_printf("[main] DHCP server ready\n");
  while (dnserv_init(IP_ADDR_ANY, 53, dns_query_proc) != ERR_OK) {
    debug_log_uart_printf("[main] DNS server init retry\n");
    sleep_ms(100);
  }
  debug_log_uart_printf("[main] DNS server ready\n");
  print_netif_addrs("USB netif", canary_usb_netif());
  debug_log_uart_printf("[main] starting NetworkTables websocket client\n");
  boot_trace_mark("dhcp/dns servers ready");
  nt4_canary_publishers_init();  // before nt4_start(), in apply_network_candidate()
  apply_network_candidate(0);
  boot_trace_mark("network candidate 0 applied");
}

// The board, LVGL, the page system and every polled client, up to the point the loop can run.
void boot_ui_and_clients(uint32_t (*lvgl_tick)()) {
  // No blanket subscribes here: each page's widgets subscribe to just the topics they show
  // (page_manager.cpp), so slot use tracks the page on screen.

  // Board bring-up (src/board/board.h); exactly one board_*.cpp is linked per CMake target.
  canary_board_init();
  boot_trace_mark("canary_board_init() done");

  lv_init();
  lv_tick_set_cb(lvgl_tick);
  boot_trace_mark("lv_init() done");

  lv_display_t *lcd = canary_board_init_lvgl();
  boot_trace_mark("canary_board_init_lvgl() done");

  if (lcd == nullptr) {
    while (true) {
      tight_loop_contents();
    }
  }

  lv_obj_t *screen = lv_screen_active();

  lv_obj_add_style(screen, &lv_theme_canary::screen_style(), 0);

  // The page manager owns the active page's widgets and subscriptions inside this container. The
  // "Connecting" splash shows at boot and after every NT4 disconnect; see
  // PAGE_MANAGER_CONNECTING_PAGE_KEY and PAGE_MANAGER_DEFAULT_PAGE_KEY.
  lv_obj_t *page_content = lv_obj_create(screen);
  lv_obj_remove_style_all(page_content);
  lv_obj_set_size(page_content, LV_PCT(100), LV_PCT(100));

  boot_trace_mark("page_manager_init()");
  page_manager_init(page_content, kBuiltinPages, kBuiltinPageCount);
  boot_trace_mark("page_loader_init()");
  page_loader_init();
  boot_trace_mark("camera_pages_init()");
  camera_pages_init();
  boot_trace_mark("bootsel_trigger_init()");
  bootsel_trigger_init();
  accent_color_feed_init();
  excluded_pages_feed_init();
  render_orientation_feed_init();
  robot_contact_init();
  // The Hub client and the HTTP status clients of the Systemcore, in the order
  // systemcore_clients.h lists them.
  boot_trace_mark("systemcore_clients::init()");
  systemcore_clients::init();

  // The last required wiring before the loop, here rather than in main() because this phase owns
  // "every polled client up to the point the loop can run" (boot_sequence.h). A fetch must not
  // start while a camera view is up, and only the page manager knows what is on screen: this probe
  // is how it says so, keeping pages/ out of log_store (see log_fetch.h). This file reaches both
  // packages already, so the seam adds no include direction.
  log_fetch_set_camera_busy_probe(&page_manager_active_page_keeps_display_awake);

  // Only now does the debug log get a network transport (before, lines go to UART and the boot
  // trace); the main-loop drain is the only code that calls udp_sendto().
#if CANARY_UDP_LOG
  if (!debug_log_udp_init(canary_usb_netif(), debug_log_udp_transport)) {
    debug_log_uart_printf("[main] debug log UDP socket create failed\n");
  }
#endif
}
