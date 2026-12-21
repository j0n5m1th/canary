// http_head::Reader, the firmware's one HTTP response-head reader: the status code, Content-Length and
// end of headers of an HTTP/1.x response, fed in whatever pieces TCP delivers it.

#include <cstdio>
#include <cstring>

#include "network/http_response_head.h"

extern "C" {
#include "unity.h"
}

using http_head::Reader;
using http_head::State;

void setUp() {}
void tearDown() {}

static size_t feed_text(Reader *r, const char *text) {
  return http_head::feed(r, reinterpret_cast<const uint8_t *>(text), std::strlen(text));
}

static const char kGood[] =
    "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 42\r\n"
    "Connection: close\r\n\r\n";

static void test_a_whole_head_gives_status_length_and_its_own_size(void) {
  Reader r;
  TEST_ASSERT_EQUAL_UINT(sizeof(kGood) - 1, feed_text(&r, kGood));
  TEST_ASSERT_EQUAL(static_cast<int>(State::kDone), static_cast<int>(r.state));
  TEST_ASSERT_EQUAL_UINT16(200, r.status);
  TEST_ASSERT_TRUE(r.have_length);
  TEST_ASSERT_EQUAL_UINT32(42, r.content_length);
}

static void test_the_status_line_split_across_calls_at_every_byte(void) {
  const size_t total = sizeof(kGood) - 1;
  for (size_t cut = 1; cut < total; ++cut) {
    Reader r;
    const uint8_t *bytes = reinterpret_cast<const uint8_t *>(kGood);
    TEST_ASSERT_EQUAL_UINT(cut, http_head::feed(&r, bytes, cut));
    TEST_ASSERT_TRUE(r.state != State::kDone);
    TEST_ASSERT_EQUAL_UINT(total - cut, http_head::feed(&r, bytes + cut, total - cut));
    TEST_ASSERT_EQUAL(static_cast<int>(State::kDone), static_cast<int>(r.state));
    TEST_ASSERT_EQUAL_UINT16(200, r.status);
    TEST_ASSERT_EQUAL_UINT32(42, r.content_length);
  }
}

static void test_a_head_without_content_length_has_none(void) {
  Reader r;
  feed_text(&r, "HTTP/1.0 200 OK\r\nServer: x\r\n\r\n");
  TEST_ASSERT_EQUAL(static_cast<int>(State::kDone), static_cast<int>(r.state));
  TEST_ASSERT_FALSE(r.have_length);
  TEST_ASSERT_EQUAL_UINT32(0, r.content_length);
}

static void test_content_length_ends_at_the_first_character_after_its_digits(void) {
  Reader r;
  feed_text(&r, "HTTP/1.1 200 OK\r\nContent-Length:  12 34\r\n\r\n");
  TEST_ASSERT_EQUAL(static_cast<int>(State::kDone), static_cast<int>(r.state));
  TEST_ASSERT_TRUE(r.have_length);
  TEST_ASSERT_EQUAL_UINT32(12, r.content_length);
}

static void test_a_non_200_status_is_reported_as_is(void) {
  Reader r;
  feed_text(&r, "HTTP/1.1 404 Not Found\r\nContent-Length: 5\r\n\r\n");
  TEST_ASSERT_EQUAL(static_cast<int>(State::kDone), static_cast<int>(r.state));
  TEST_ASSERT_EQUAL_UINT16(404, r.status);
  TEST_ASSERT_EQUAL_UINT32(5, r.content_length);
}

static void test_body_bytes_in_the_same_segment_are_left_unconsumed(void) {
  static const char kSegment[] = "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nbody";
  Reader r;
  const size_t used = feed_text(&r, kSegment);
  TEST_ASSERT_EQUAL_UINT(sizeof(kSegment) - 1 - 4, used);
  TEST_ASSERT_EQUAL_STRING("body", kSegment + used);
  TEST_ASSERT_EQUAL(static_cast<int>(State::kDone), static_cast<int>(r.state));
  // Once done, nothing more is consumed.
  TEST_ASSERT_EQUAL_UINT(0, feed_text(&r, "more"));
}

static void test_an_oversize_header_line_is_skipped_and_the_head_still_reads(void) {
  char head[400];
  char filler[200];
  std::memset(filler, 'a', sizeof(filler) - 1);
  filler[sizeof(filler) - 1] = '\0';
  std::snprintf(head, sizeof(head), "HTTP/1.1 200 OK\r\nX-Long: %s\r\nContent-Length: 7\r\n\r\n",
                filler);
  Reader r;
  TEST_ASSERT_EQUAL_UINT(std::strlen(head), feed_text(&r, head));
  TEST_ASSERT_EQUAL(static_cast<int>(State::kDone), static_cast<int>(r.state));
  TEST_ASSERT_EQUAL_UINT32(7, r.content_length);
}

static void test_a_long_reason_phrase_is_fine_and_the_status_is_known_before_the_head_ends(void) {
  char head[400];
  char filler[200];
  std::memset(filler, 'a', sizeof(filler) - 1);
  filler[sizeof(filler) - 1] = '\0';
  std::snprintf(head, sizeof(head), "HTTP/1.1 404 %s\r\n\r\n", filler);
  Reader r;
  feed_text(&r, "HTTP/1.1 404");
  TEST_ASSERT_EQUAL(static_cast<int>(State::kHeaders), static_cast<int>(r.state));
  TEST_ASSERT_EQUAL_UINT16(404, r.status);
  feed_text(&r, head + 12);
  TEST_ASSERT_EQUAL(static_cast<int>(State::kDone), static_cast<int>(r.state));
}

static void test_a_status_line_that_is_not_http_is_bad(void) {
  Reader r;
  feed_text(&r, "SSH-2.0-OpenSSH\r\n\r\n");
  TEST_ASSERT_EQUAL(static_cast<int>(State::kBad), static_cast<int>(r.state));
  r = Reader{};
  feed_text(&r, "HTTP/1.1 2x0 OK\r\n\r\n");
  TEST_ASSERT_EQUAL(static_cast<int>(State::kBad), static_cast<int>(r.state));
}

static void test_a_content_length_past_32_bits_saturates(void) {
  Reader r;
  feed_text(&r, "HTTP/1.1 200 OK\r\nContent-Length: 4294967296\r\n\r\n");
  TEST_ASSERT_EQUAL(static_cast<int>(State::kDone), static_cast<int>(r.state));
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, r.content_length);
}

static void test_the_header_name_is_case_insensitive_and_spaces_are_skipped(void) {
  Reader r;
  feed_text(&r, "HTTP/1.1 200 OK\r\ncontent-LENGTH:   17\r\n\r\n");
  TEST_ASSERT_EQUAL(static_cast<int>(State::kDone), static_cast<int>(r.state));
  TEST_ASSERT_EQUAL_UINT32(17, r.content_length);
}

static void test_a_head_cut_short_stays_incomplete(void) {
  Reader r;
  feed_text(&r, "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n");
  TEST_ASSERT_EQUAL(static_cast<int>(State::kHeaders), static_cast<int>(r.state));
}

static bool chunked_after(const char *head) {
  Reader r;
  feed_text(&r, head);
  TEST_ASSERT_EQUAL(static_cast<int>(State::kDone), static_cast<int>(r.state));
  return r.chunked;
}

static void test_a_transfer_encoding_other_than_identity_marks_the_body_framed(void) {
  TEST_ASSERT_TRUE(chunked_after("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"));
  TEST_ASSERT_TRUE(chunked_after("HTTP/1.1 200 OK\r\ntransfer-ENCODING:gzip, chunked\r\n\r\n"));
  TEST_ASSERT_TRUE(chunked_after(
      "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nTransfer-Encoding:\t Chunked\r\n\r\n"));
}

static void test_no_transfer_encoding_or_identity_leaves_the_body_unframed(void) {
  TEST_ASSERT_FALSE(chunked_after(kGood));
  TEST_ASSERT_FALSE(chunked_after("HTTP/1.1 200 OK\r\nTransfer-Encoding: identity\r\n\r\n"));
  TEST_ASSERT_FALSE(chunked_after("HTTP/1.1 200 OK\r\nTransfer-Encoding:\r\n\r\n"));
  TEST_ASSERT_FALSE(
      chunked_after("HTTP/1.1 200 OK\r\nTrailer: Transfer-Encoding: chunked\r\n\r\n"));
  TEST_ASSERT_FALSE(chunked_after("HTTP/1.1 200 OK\r\nTransfer-Encodin: chunked\r\n\r\n"));
}

static void test_the_transfer_encoding_header_split_across_calls_is_still_seen(void) {
  static const char kHead[] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
  const uint8_t *bytes = reinterpret_cast<const uint8_t *>(kHead);
  const size_t total = sizeof(kHead) - 1;
  for (size_t cut = 1; cut < total; ++cut) {
    Reader r;
    http_head::feed(&r, bytes, cut);
    http_head::feed(&r, bytes + cut, total - cut);
    TEST_ASSERT_TRUE(r.chunked);
    TEST_ASSERT_EQUAL(static_cast<int>(State::kDone), static_cast<int>(r.state));
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_whole_head_gives_status_length_and_its_own_size);
  RUN_TEST(test_the_status_line_split_across_calls_at_every_byte);
  RUN_TEST(test_a_head_without_content_length_has_none);
  RUN_TEST(test_content_length_ends_at_the_first_character_after_its_digits);
  RUN_TEST(test_a_non_200_status_is_reported_as_is);
  RUN_TEST(test_body_bytes_in_the_same_segment_are_left_unconsumed);
  RUN_TEST(test_an_oversize_header_line_is_skipped_and_the_head_still_reads);
  RUN_TEST(test_a_long_reason_phrase_is_fine_and_the_status_is_known_before_the_head_ends);
  RUN_TEST(test_a_status_line_that_is_not_http_is_bad);
  RUN_TEST(test_a_content_length_past_32_bits_saturates);
  RUN_TEST(test_the_header_name_is_case_insensitive_and_spaces_are_skipped);
  RUN_TEST(test_a_head_cut_short_stays_incomplete);
  RUN_TEST(test_a_transfer_encoding_other_than_identity_marks_the_body_framed);
  RUN_TEST(test_no_transfer_encoding_or_identity_leaves_the_body_unframed);
  RUN_TEST(test_the_transfer_encoding_header_split_across_calls_is_still_seen);
  return UNITY_END();
}
