// src/network/tcp_queue.c, the one shared request send, driven straight against the fake lwIP's
// tcp_write()/tcp_output() fault injection (fake_tcp_fail_next_write(), fake_tcp_fail_next_output()
// -- see fake_lwip.h). This is the contract every client call site depends on: the error a failing
// tcp_output() maps to, and the one a failing tcp_write() must keep. The pre-helper code at
// camera_stream.cpp's and log_fetch.cpp's request sends closed the connection on any tcp_output()
// error, which is exactly the behavior the two queued-send cases below pin the other way.

#include <string.h>

#include "fake_lwip.h"
#include "lwip/err.h"
#include "lwip/tcp.h"
#include "network/tcp_queue.h"
#include "unity.h"

static void fail_hook(const char *msg) {
  TEST_FAIL_MESSAGE(msg);
}

static const char kRequest[] = "GET / HTTP/1.1\r\nHost: 10.0.0.2:4808\r\n\r\n";

static struct tcp_pcb *open_pcb(void) {
  struct tcp_pcb *pcb = tcp_new();
  TEST_ASSERT_NOT_NULL(pcb);
  return pcb;
}

// The whole request, exactly once, in the pcb's send queue.
static void assert_queued_once(struct tcp_pcb *pcb) {
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  char out[128];
  const size_t n = fake_tcp_take_written(pcb, (uint8_t *)out, sizeof out);
  TEST_ASSERT_EQUAL_UINT(sizeof kRequest - 1, n);
  TEST_ASSERT_EQUAL_INT(0, memcmp(out, kRequest, n));
}

void setUp(void) {
  fake_lwip_set_fail_hook(fail_hook);
  fake_lwip_reset();
}

void tearDown(void) {
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_lwip_set_fail_hook(NULL);
}

static void test_a_good_request_is_written_once_and_flushed_once(void) {
  struct tcp_pcb *pcb = open_pcb();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_queue_request(pcb, kRequest, sizeof kRequest - 1));
  assert_queued_once(pcb);
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_output_calls(pcb));
  tcp_close(pcb);
}

// tcp_write() copied the bytes; the flush failed only transiently. The send is a success (a caller
// that retried it would queue the request twice -- test_nt4_ws_tx's test pins that half), and a
// strict caller would close a good connection here.
static void test_a_transient_output_err_mem_is_a_queued_send(void) {
  struct tcp_pcb *pcb = open_pcb();
  fake_tcp_fail_next_output(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_queue_request(pcb, kRequest, sizeof kRequest - 1));
  assert_queued_once(pcb);
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_output_calls(pcb));
  tcp_close(pcb);
}

static void test_a_transient_output_err_rte_is_a_queued_send(void) {
  struct tcp_pcb *pcb = open_pcb();
  fake_tcp_fail_next_output(ERR_RTE, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_queue_request(pcb, kRequest, sizeof kRequest - 1));
  assert_queued_once(pcb);
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_output_calls(pcb));
  tcp_close(pcb);
}

// The write stage decides back-pressure, and the caller must see it: ERR_MEM comes back verbatim
// (both clients' owed-send retry, ws_session.h, depends on it), no flush is attempted, nothing was
// queued. A mapping that folded this into ERR_OK would silently drop the request.
static void test_a_write_err_mem_is_returned_verbatim_and_never_flushed(void) {
  struct tcp_pcb *pcb = open_pcb();
  fake_tcp_fail_next_write(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_MEM, tcp_queue_request(pcb, kRequest, sizeof kRequest - 1));
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_written_len(pcb));
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_output_calls(pcb));
  tcp_close(pcb);
}

// A tcp_output() error that is not transient says the pcb is in trouble: it comes back so the
// caller closes the connection (which is what every client here does on a failed send).
static void test_a_hard_output_error_is_returned(void) {
  struct tcp_pcb *pcb = open_pcb();
  fake_tcp_fail_next_output(ERR_ABRT, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_ABRT, tcp_queue_request(pcb, kRequest, sizeof kRequest - 1));
  assert_queued_once(pcb);
  fake_tcp_fail_next_output(ERR_RST, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_RST, tcp_queue_request(pcb, kRequest, sizeof kRequest - 1));
  TEST_ASSERT_EQUAL_UINT(2, fake_tcp_output_calls(pcb));
  tcp_close(pcb);
}

// Rejected before the pcb is touched (tcp_write()'s length is a u16_t: 0x10000 must be refused,
// not truncated to zero).
static void test_a_null_empty_or_oversized_request_is_err_val_without_touching_the_pcb(void) {
  struct tcp_pcb *pcb = open_pcb();
  TEST_ASSERT_EQUAL_INT8(ERR_VAL, tcp_queue_request(pcb, NULL, 10));
  TEST_ASSERT_EQUAL_INT8(ERR_VAL, tcp_queue_request(pcb, kRequest, 0));
  TEST_ASSERT_EQUAL_INT8(ERR_VAL, tcp_queue_request(pcb, kRequest, 0x10000u));
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_write_calls(pcb));
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_output_calls(pcb));
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_written_len(pcb));
  tcp_close(pcb);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_good_request_is_written_once_and_flushed_once);
  RUN_TEST(test_a_transient_output_err_mem_is_a_queued_send);
  RUN_TEST(test_a_transient_output_err_rte_is_a_queued_send);
  RUN_TEST(test_a_write_err_mem_is_returned_verbatim_and_never_flushed);
  RUN_TEST(test_a_hard_output_error_is_returned);
  RUN_TEST(test_a_null_empty_or_oversized_request_is_err_val_without_touching_the_pcb);
  return UNITY_END();
}
