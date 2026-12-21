#include "lwip_tcp_close.h"
#include "uptime_ms.h"
#include "camera/camera_stream.h"

#ifndef CANARY_STACK_WATERMARK
#define CANARY_STACK_WATERMARK 0
#endif

#if CANARY_STACK_WATERMARK
#include <atomic>

#include "stack_watermark.h"
#endif
#include <cstdio>
#include <cstring>

#include "board/board.h"
#include "camera/camera_connection.h"
#include "camera/camera_jpeg.h"
#include "camera/camera_layout.h"
#include "camera/camera_scale.h"
#include "camera/camera_url_check.h"
#include "camera/frame_exchange.h"
#include "camera/mjpeg_stream.h"
#include "debug_log.h"
#include "hardware/sync.h"
#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "network/tcp_queue.h"
#include "pico/flash.h"
#include "pico/multicore.h"
#include "pico/time.h"
#include "tusb.h"

namespace {

// How long closing a stream waits for core1 to finish a frame. A
// decode is tens of ms, and the blit callback checks s_open and aborts the
// rest of the frame, so in practice this returns within one strip.
constexpr uint32_t kCloseWaitUs = 500 * 1000;
constexpr size_t kCore1StackSizeBytes = 3 * 1024;

// ---------------------------------------------------------------------------
// Frame handoff between the cores (camera/frame_exchange.h), under one hardware spin lock.
// ---------------------------------------------------------------------------

struct SlotLockPort {
  spin_lock_t *lock = nullptr;
  bool claimed() const {
    return lock != nullptr;
  }
  void claim() {
    lock = spin_lock_instance(spin_lock_claim_unused(true));
  }  // first open only
  uint32_t acquire() {
    return spin_lock_blocking(lock);
  }
  void release(uint32_t saved) {
    spin_unlock(lock, saved);
  }
  void wake() {
    __sev();
  }  // core1 __wfe()s when nothing is Ready
};

FrameExchange<SlotLockPort> s_exchange;

// The memory camera_stream_reserve() holds from LVGL's pool for core1: the decoder's state and the
// frame pair. Freed only by camera_stream_release(), and only when core1 is idle.
void *s_workspace = nullptr;
uint8_t *s_buffer_a = nullptr;
uint8_t *s_buffer_b = nullptr;
size_t s_capacity = 0;  // each frame buffer's size; 0 = nothing reserved
// Set once a release timed out with core1 possibly still decoding into that memory, which is then
// left allocated: no later page may be handed a second set.
bool s_stranded = false;

// Written by core0 before a frame is handed off, read by core1.
volatile bool s_open = false;
lv_area_t s_dest = {};
// Bumped (under s_dest_lock) every time core0 moves the video area, so a frame core1 is
// part-way through drawing can tell the area it was fitted to is gone and stop.
volatile uint32_t s_dest_generation = 0;
spin_lock_t *s_dest_lock = nullptr;

CameraStreamStats s_stats = {};

bool s_core1_launched = false;
alignas(8) uint32_t s_core1_stack[kCore1StackSizeBytes / sizeof(uint32_t)];

#if CANARY_STACK_WATERMARK
constexpr size_t kCore1StackGuardReserveWords = 32 / sizeof(uint32_t);
std::atomic<uint32_t> s_core1_stack_peak_bytes{0};
#endif

// ---------------------------------------------------------------------------
// Connection state (core0 only). When to connect, retry or give up on a quiet connection, and what
// state to report, is camera_connection.h; this file owns the pcb and feeds it events.
// ---------------------------------------------------------------------------

CameraConnection s_connection;
tcp_pcb *s_pcb = nullptr;
ip4_addr_t s_addr;
uint16_t s_port = 0;
char s_host[16] = {};
char s_path[96] = {};
mjpeg_stream_t s_parser;

// "http://a.b.c.d[:port][/path]".
bool parse_url(const char *url, ip4_addr_t *addr, uint16_t *port, char *host, size_t host_size,
               char *path, size_t path_size) {
  static const char kScheme[] = "http://";
  if (!camera_url_is_allowed(url) || strncmp(url, kScheme, sizeof(kScheme) - 1) != 0) {
    return false;
  }
  const char *p = url + sizeof(kScheme) - 1;
  const char *host_end = p;
  while (*host_end != '\0' && *host_end != ':' && *host_end != '/') {
    ++host_end;
  }
  const size_t host_len = (size_t)(host_end - p);
  if (host_len == 0 || host_len >= host_size) {
    return false;
  }
  memcpy(host, p, host_len);
  host[host_len] = '\0';
  if (ip4addr_aton(host, addr) != 1) {
    return false;
  }
  *port = 80;
  p = host_end;
  if (*p == ':') {
    ++p;
    unsigned value = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '9' && digits < 6) {
      value = value * 10 + (unsigned)(*p - '0');
      ++p;
      ++digits;
    }
    if (digits == 0 || value == 0 || value > 65535) {
      return false;
    }
    *port = (uint16_t)value;
  }
  const char *path_src = *p == '/' ? p : "/";
  const size_t path_len = strlen(path_src);
  if (path_len >= path_size) {
    return false;
  }
  memcpy(path, path_src, path_len + 1);
  return true;
}

// ---------------------------------------------------------------------------
// core1: decode + blit.
// ---------------------------------------------------------------------------

struct DrawContext {
  lv_area_t dest;
  uint32_t generation;
  camera_layout::Fit fit;  // zero until choose_scale() has run
};

// Fits the frame inside dest (camera_layout::fit(): scaled to the page, aspect kept, never
// enlarged, centered) and has the decoder downscale by the smallest 1/1, 1/2 or 1/4 step that
// is still at least that big; draw_block() shrinks the rest.
int choose_scale(const camera_jpeg_info_t *info,
                 void *user) {  // once per frame: runs from flash, not SRAM
  DrawContext &context = *static_cast<DrawContext *>(user);
  if (info->width <= 0 || info->height <= 0) {
    return -1;
  }
  // In the display's logical frame, so this is the same whichever way the board is held
  // (camera_layout.h): a landscape frame in a portrait page is fitted to its width.
  const camera_layout::Rect dest = {context.dest.x1, context.dest.y1, context.dest.x2,
                                    context.dest.y2};
  const camera_layout::Fit fit = camera_layout::fit(info->width, info->height, dest);
  context.fit = fit;
  return fit.shift;
}

bool __not_in_flash_func(draw_block)(const camera_jpeg_block_t *block, void *user) {
  if (!s_open) {
    return false;  // stream closed mid-frame: stop drawing now
  }
  const DrawContext &context = *static_cast<const DrawContext *>(user);
  if (s_dest_generation != context.generation) {
    // The video area moved (the board was turned) since this frame was fitted to it:
    // its remaining blocks would land at the old place. The next frame uses the new one.
    return false;
  }
  camera_scale::BlockMap map;
  if (!camera_scale::map_block(context.fit, block->x, block->y, block->width, block->height,
                               &map)) {
    return true;  // this block rounds away at the current scale
  }
  const int32_t x1 = context.fit.x + map.x;
  const int32_t y1 = context.fit.y + map.y;
  const int32_t x2 = x1 + map.w - 1;
  const int32_t y2 = y1 + map.h - 1;
  // fit() keeps the picture inside dest, so this only catches a stale or corrupt context.
  if (x1 < context.dest.x1 || y1 < context.dest.y1 || x2 > context.dest.x2 ||
      y2 > context.dest.y2) {
    return true;
  }
  // The block is the decoder's own buffer, which it refills for the next MCU row and does not
  // read again, so the callback may shrink it in place (see camera_scale::resample()). A 1:1
  // block is blitted as it is.
  uint16_t *pixels = block->pixels;
  int32_t pitch = block->pitch;
  if (map.w != map.src_w || map.h != map.src_h) {
    camera_scale::resample(pixels, map.w, map.w, map.h, pixels, pitch, map.src_w, map.src_h);
    pitch = map.w;
  }
  const lv_area_t area = {x1, y1, x2, y2};
  canary_board_blit(area, pixels, pitch);
  return true;
}

void decode_frame(const uint8_t *jpeg, size_t size) {
  DrawContext context = {};
  {
    const uint32_t saved = spin_lock_blocking(s_dest_lock);
    context.dest = s_dest;
    context.generation = s_dest_generation;
    spin_unlock(s_dest_lock, saved);
  }
  const uint64_t start_us = time_us_64();
  camera_jpeg_info_t info = {};
  const bool ok = camera_jpeg_decode(jpeg, size, choose_scale, draw_block, &context, &info);
  s_stats.last_decode_us = (uint32_t)(time_us_64() - start_us);
  s_stats.source_width = (uint16_t)info.width;
  s_stats.source_height = (uint16_t)info.height;
  // What was drawn, not what was decoded: the widget repaints its backdrop when this shrinks.
  // Only when a frame got as far as being fitted: one whose header failed to parse leaves
  // the fit zero, which would read as "shrank to nothing" and blank the picture.
  if (context.fit.out_w > 0 && context.fit.out_h > 0) {
    s_stats.drawn_width = (uint16_t)context.fit.out_w;
    s_stats.drawn_height = (uint16_t)context.fit.out_h;
  }
  if (ok) {
    ++s_stats.frames_decoded;
  } else if (s_open) {
    ++s_stats.decode_errors;
  }
}

void core1_main() {
  // So the log store's flash writes (src/log_store/) can park this core: it executes from flash.
  flash_safe_execute_core_init();
  for (;;) {
    const auto frame = s_exchange.take_newest();
    if (frame.buffer == nullptr) {
      __wfe();  // core0 __sev()s on every handoff
      continue;
    }
    decode_frame(frame.buffer, frame.size);
#if CANARY_STACK_WATERMARK
    const uint32_t *const stack_begin = s_core1_stack + kCore1StackGuardReserveWords;
    const uint32_t *const stack_top =
        s_core1_stack + sizeof(s_core1_stack) / sizeof(s_core1_stack[0]);
    const uint32_t used = (uint32_t)stack_watermark_used_bytes(stack_begin, stack_top);
    uint32_t peak = s_core1_stack_peak_bytes.load(std::memory_order_relaxed);
    while (used > peak &&
           !s_core1_stack_peak_bytes.compare_exchange_weak(peak, used, std::memory_order_relaxed)) {
    }
#endif
    s_exchange.finish(frame.slot);
  }
}

// ---------------------------------------------------------------------------
// core0: frame buffers and the HTTP connection.
// ---------------------------------------------------------------------------

// Gives the parser a free buffer if it has none.
void claim_fill_slot() {
  if (uint8_t *buffer = s_exchange.claim_fill()) {
    mjpeg_stream_set_buffer(&s_parser, buffer, s_capacity);
  }
}

// A complete frame is in the parser's buffer: hand it to core1 and carry on in the other one.
void hand_off_frame() {
  ++s_stats.frames_received;
  const auto handoff = s_exchange.hand_off(s_parser.len);
  if (handoff.dropped_older) {
    ++s_stats.frames_dropped;
  }
  mjpeg_stream_set_buffer(&s_parser, handoff.next_buffer, handoff.next_buffer ? s_capacity : 0);
}

// True if the pcb had to be aborted, which a caller inside an lwIP callback
// must report by returning ERR_ABRT.
bool close_pcb() {
  return lwip_tcp_release(&s_pcb);
}

// Both return close_pcb()'s result.
bool connection_lost() {
  const bool aborted = close_pcb();
  s_connection.connection_lost(uptime_ms());
  return aborted;
}

bool http_error(uint16_t status) {
  const bool aborted = close_pcb();
  s_connection.http_error(uptime_ms(), status);
  return aborted;
}

err_t on_recv(void *, tcp_pcb *pcb, pbuf *p, err_t err) {
  if (p == nullptr) {
    debug_log_linef("[camera] server closed the stream");
    return lwip_tcp_callback_result(connection_lost());
  }
  if (err != ERR_OK) {
    pbuf_free(p);
    return lwip_tcp_callback_result(connection_lost());
  }
  s_connection.activity(uptime_ms());
  s_stats.bytes_received += p->tot_len;
  for (pbuf *q = p; q != nullptr; q = q->next) {
    const uint8_t *data = static_cast<const uint8_t *>(q->payload);
    size_t left = q->len;
    while (left > 0) {
      claim_fill_slot();
      bool frame_done = false;
      const size_t used = mjpeg_stream_push(&s_parser, data, left, &frame_done);
      data += used;
      left -= used;
      if (frame_done) {
        hand_off_frame();
      }
      if (s_parser.state == MJPEG_STREAM_ERROR) {
        debug_log_linef("[camera] HTTP %d from %s:%u%s", s_parser.http_status, s_host,
                        (unsigned)s_port, s_path);
        tcp_recved(pcb, p->tot_len);
        pbuf_free(p);
        return lwip_tcp_callback_result(http_error(static_cast<uint16_t>(s_parser.http_status)));
      }
      if (used == 0 && !frame_done) {
        break;
      }
    }
  }
  s_connection.data_ok();
  tcp_recved(pcb, p->tot_len);
  pbuf_free(p);
  return ERR_OK;
}

void on_err(void *, err_t err) {
  debug_log_linef("[camera] tcp_err %d", (int)err);
  s_pcb = nullptr;  // already freed by lwIP
  connection_lost();
}

err_t on_connected(void *, tcp_pcb *pcb, err_t err) {
  if (err != ERR_OK) {
    return lwip_tcp_callback_result(connection_lost());
  }
  char request[192];
  const int n = snprintf(request, sizeof(request),
                         "GET %s HTTP/1.1\r\nHost: %s:%u\r\nUser-Agent: canary\r\n"
                         "Connection: close\r\n\r\n",
                         s_path, s_host, (unsigned)s_port);
  if (n <= 0 || (size_t)n >= sizeof(request) ||
      tcp_queue_request(pcb, request, (size_t)n) != ERR_OK) {
    return lwip_tcp_callback_result(connection_lost());
  }
  s_connection.activity(uptime_ms());
  debug_log_linef("[camera] connected to %s:%u, GET %s", s_host, (unsigned)s_port, s_path);
  return ERR_OK;
}

// Not on http_get: a stream never completes, silence means reconnect (camera_stream_poll) rather
// than finish, and the recv callback is the core1 frame handoff. The full reasons are in
// network/http_get.h.
void begin_connect() {
  if (!tud_ready()) {
    s_connection.connect_deferred(uptime_ms());
    return;
  }
  tcp_pcb *pcb = tcp_new();
  if (pcb == nullptr) {
    s_connection.connect_deferred(uptime_ms());
    return;
  }
  tcp_arg(pcb, nullptr);
  tcp_err(pcb, on_err);
  tcp_recv(pcb, on_recv);
  s_pcb = pcb;
  mjpeg_stream_init(&s_parser, nullptr, 0);
  if (uint8_t *buffer = s_exchange.fill_buffer()) {
    mjpeg_stream_set_buffer(&s_parser, buffer, s_capacity);
  }
  s_connection.connecting(uptime_ms());
  if (tcp_connect(pcb, reinterpret_cast<const ip_addr_t *>(&s_addr), s_port, on_connected) !=
      ERR_OK) {
    tcp_abort(pcb);
    s_pcb = nullptr;
    s_connection.connect_failed(uptime_ms());
  }
}

// True while core1 is inside a frame of a stream that was closed (a close that timed out).
bool core1_still_decoding() {
  return s_exchange.port().claimed() && s_exchange.any_decoding();
}

}  // namespace

bool camera_stream_core1_launched() {
  return s_core1_launched;
}

// Stops the stream: true if core1 was idle, so the reserved memory may be freed; false if the wait
// timed out and core1 may still be writing into it.
static bool close_stream() {
  if (!s_connection.is_open()) {
    return !core1_still_decoding();
  }
  s_open = false;
  s_connection.close();
  close_pcb();
  // Take back every buffer core1 hasn't started on, then wait out the one
  // it has (its blit callback sees s_open and stops early).
  const uint64_t deadline = time_us_64() + kCloseWaitUs;
  bool decoding;
  for (;;) {
    decoding = s_exchange.release_idle();
    if (!decoding || time_us_64() >= deadline) {
      break;
    }
    tight_loop_contents();
  }
  CameraStreamStats stats;
  camera_stream_get_stats(&stats);
  debug_log_linef("[camera] closed (%lu received, %lu drawn, %lu dropped)",
                  (unsigned long)stats.frames_received, (unsigned long)stats.frames_decoded,
                  (unsigned long)stats.frames_dropped);
  return !decoding;
}

// Only while no stream is open on it (core1 reads the workspace pointer; camera_jpeg.c).
static void free_reserved() {
  camera_jpeg_set_workspace(nullptr, 0);
  lv_free(s_workspace);
  lv_free(s_buffer_a);
  lv_free(s_buffer_b);
  s_workspace = nullptr;
  s_buffer_a = s_buffer_b = nullptr;
  s_capacity = 0;
}

CameraMemory camera_stream_reserve() {
  if (s_stranded) {
    return CameraMemory::kRestartNeeded;
  }
  if (s_capacity != 0) {
    return CameraMemory::kReady;  // already held: a second reserve must not overwrite it
  }
  // The decoder's state comes first: it is a fixed need, and the frame pair takes the largest
  // size that is left.
  const size_t workspace_size = camera_jpeg_workspace_size();
  s_workspace = lv_malloc(workspace_size);
  if (s_workspace == nullptr || !camera_jpeg_set_workspace(s_workspace, workspace_size)) {
    free_reserved();
    debug_log_linef("[camera] no memory for the decoder");
    return CameraMemory::kOutOfMemory;
  }
  for (size_t capacity : kCameraFrameCapacities) {
    s_buffer_a = static_cast<uint8_t *>(lv_malloc(capacity));
    s_buffer_b = static_cast<uint8_t *>(lv_malloc(capacity));
    if (s_buffer_a != nullptr && s_buffer_b != nullptr) {
      s_capacity = capacity;
      return CameraMemory::kReady;
    }
    lv_free(s_buffer_a);
    lv_free(s_buffer_b);
    s_buffer_a = s_buffer_b = nullptr;
  }
  free_reserved();
  debug_log_linef("[camera] no memory for frame buffers");
  return CameraMemory::kOutOfMemory;
}

size_t camera_stream_frame_capacity() {
  return s_capacity;
}

bool camera_stream_open(const char *url, const lv_area_t &dest) {
  if (!close_stream()) {
    // core1 may still be writing into the old buffers: do not hand them to a new stream.
    s_connection.refuse(CameraStreamState::kCore1Busy);
    return false;
  }
  if (!parse_url(url, &s_addr, &s_port, s_host, sizeof(s_host), s_path, sizeof(s_path)) ||
      s_capacity == 0) {
    s_connection.refuse(CameraStreamState::kBadUrl);
    return false;
  }
  if (!s_exchange.port().claimed()) {
    s_exchange.port().claim();
    s_dest_lock = spin_lock_instance(spin_lock_claim_unused(true));
  }
  s_exchange.open(s_buffer_a, s_buffer_b);
  s_stats = {};
  camera_stream_set_dest(dest);
  claim_fill_slot();
  s_open = true;
  if (!s_core1_launched) {
#if CANARY_STACK_WATERMARK
    stack_watermark_seed(s_core1_stack + kCore1StackGuardReserveWords,
                         s_core1_stack + sizeof(s_core1_stack) / sizeof(s_core1_stack[0]));
#endif
    s_core1_launched = true;
    multicore_launch_core1_with_stack(core1_main, s_core1_stack, sizeof(s_core1_stack));
  }
  s_connection.open(uptime_ms());
  debug_log_linef("[camera] open %s:%u%s (buffers 2x%u B)", s_host, (unsigned)s_port, s_path,
                  (unsigned)s_capacity);
  return true;
}

void camera_stream_release() {
  if (close_stream()) {
    free_reserved();
  } else {
    s_stranded = true;
    debug_log_linef("[camera] core1 still decoding at close, buffers and decoder state kept");
  }
}

void camera_stream_set_dest(const lv_area_t &dest) {
  if (s_dest_lock == nullptr) {
    s_dest = dest;
    ++s_dest_generation;
    return;
  }
  const uint32_t saved = spin_lock_blocking(s_dest_lock);
  s_dest = dest;
  ++s_dest_generation;
  spin_unlock(s_dest_lock, saved);
}

void camera_stream_poll() {
  switch (s_connection.poll(uptime_ms())) {
    case CameraConnection::Poll::kIdle:
      return;
    case CameraConnection::Poll::kConnectNow:
      begin_connect();
      return;
    case CameraConnection::Poll::kWatching:
      claim_fill_slot();
      return;
    case CameraConnection::Poll::kStalled:
      claim_fill_slot();
      debug_log_linef("[camera] no data for %lu ms, reconnecting", (unsigned long)kCameraStallMs);
      close_pcb();
      return;
  }
}

CameraStreamState camera_stream_state() {
  return s_connection.state();
}

uint16_t camera_stream_http_status() {
  return s_connection.http_status();
}

void camera_stream_get_stats(CameraStreamStats *out) {
  *out = s_stats;
  out->frames_oversize = s_parser.dropped_oversize;
  out->frames_dropped += s_parser.dropped_no_buffer + out->frames_oversize;
}

#if CANARY_STACK_WATERMARK
uint32_t camera_stream_core1_stack_peak_bytes() {
  return s_core1_stack_peak_bytes.load(std::memory_order_relaxed);
}

size_t camera_stream_core1_stack_size_bytes() {
  return kCore1StackSizeBytes - 32;
}
#endif
