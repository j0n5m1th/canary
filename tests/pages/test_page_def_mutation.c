// Robustness of the page definition parser under damaged input: valid pages
// (the valid corpus files plus a few built-in ones) are mutated with a fixed-seed
// generator and parsed from an exactly-sized heap block, so a read past `len` is
// what a sanitizer or valgrind would flag. Whatever the input, the result must be
// a consistent verdict: true exactly when the code is PAGE_DEF_OK, a valid code
// otherwise, NUL-terminated path and detail, and a bounded error line.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "page_def_corpus.h"
#include "page_def_json.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

#define MUTATIONS_PER_DOCUMENT 4000

static const char *const kSamples[] = {
    // Two layouts, several kinds.
    "{\"version\":1,\"order\":10,\"hidden\":false,\"landscape\":{\"grid\":[8,4]},"
    "\"portrait\":{\"grid\":[4,8]},\"widgets\":["
    "{\"type\":\"numeric\",\"topic\":\"/Robot/Shot/Distance\",\"label\":\"Dist\","
    "\"decimals\":2,\"unit\":\" m\","
    "\"landscape\":{\"at\":[0,1],\"size\":[8,1]},\"portrait\":{\"at\":[0,1],\"size\":[4,1]}},"
    "{\"type\":\"boolean\",\"topic\":\"/Robot/Ready\",\"label\":\"R\\u00e9ady\",\"invert\":true,"
    "\"landscape\":{\"at\":[0,0],\"size\":[2,1]},\"portrait\":{\"at\":[0,0],\"size\":[2,1]}},"
    "{\"type\":\"number_bar\",\"topic\":\"/Robot/V\",\"label\":\"V\",\"decimals\":1,"
    "\"min\":-12.5,\"max\":1e3,"
    "\"landscape\":{\"at\":[0,2],\"size\":[4,2]},\"portrait\":{\"at\":[0,2],\"size\":[4,2]}}]}",
    // Portrait "same", a BOM, odd whitespace, board-friendly kinds without a topic.
    "\xEF\xBB\xBF{\r\n\t\"version\" : 1 , \"order\":-3,\n\"landscape\":{\"grid\":[6,3]},"
    "\"portrait\":\"same\",\"widgets\":[{\"type\":\"can_status\",\"label\":\"CAN\","
    "\"landscape\":{\"at\":[0,0],\"size\":[3,1]}},{\"type\":\"command_button\","
    "\"topic\":\"/Robot/Cmd\",\"label\":\"\xC3\xA9\xF0\x9F\x98\x80\","
    "\"landscape\":{\"at\":[3,0],\"size\":[3,1]}}]}",
    // Keys in another order, escapes, a slider.
    "{\"widgets\":[{\"portrait\":{\"size\":[2,2],\"at\":[0,0]},\"landscape\":{\"size\":[2,2],"
    "\"at\":[0,0]},\"max\":100,\"min\":0,\"unit\":\"%\",\"decimals\":0,\"label\":\"S\\/L\","
    "\"topic\":\"/Robot\\/Slider\",\"type\":\"number_slider\"}],\"hidden\":true,"
    "\"portrait\":{\"grid\":[2,2]},\"order\":1000,\"landscape\":{\"grid\":[2,2]},\"version\":1}",
};

static uint32_t g_rng;

static uint32_t next_random(void) {
  g_rng = g_rng * 1664525u + 1013904223u;
  return g_rng >> 8;
}

// Parses text[0, len) from an exactly-sized heap block and checks the verdict.
static void check_one(const char *text, size_t len, size_t *accepted) {
  char *exact = (char *)malloc(len ? len : 1);
  TEST_ASSERT_NOT_NULL(exact);
  if (len) {
    memcpy(exact, text, len);
  }
  page_def_t page;
  page_def_error_t err;
  memset(&err, 0xCC, sizeof(err));
  bool ok = page_def_parse(exact, len, &page, &err);
  free(exact);

  TEST_ASSERT_TRUE((unsigned)err.code < (unsigned)PAGE_DEF_ERR_COUNT);
  TEST_ASSERT_EQUAL_INT(ok, err.code == PAGE_DEF_OK);
  TEST_ASSERT_NOT_NULL(memchr(err.path, '\0', sizeof(err.path)));
  TEST_ASSERT_NOT_NULL(memchr(err.detail, '\0', sizeof(err.detail)));
  TEST_ASSERT_NULL(strchr(err.detail, '\n'));
  char line[PAGE_DEF_ERROR_PATH_MAX + PAGE_DEF_ERROR_DETAIL_MAX + 8];
  size_t n = page_def_error_format(&err, line, sizeof(line));
  TEST_ASSERT_EQUAL_size_t(strlen(line), n);
  TEST_ASSERT_TRUE(n < sizeof(line));
  if (ok) {
    ++*accepted;
    TEST_ASSERT_TRUE(page.widget_count >= 1 && page.widget_count <= PAGE_DEF_MAX_WIDGETS);
    TEST_ASSERT_EQUAL_STRING("", err.path);
  } else {
    TEST_ASSERT_TRUE(err.detail[0] != '\0');
    // A short buffer too: the formatter must stay inside it.
    char tiny[7];
    size_t t = page_def_error_format(&err, tiny, sizeof(tiny));
    TEST_ASSERT_TRUE(t < sizeof(tiny));
  }
}

// Applies one random damage to a copy of src and parses it.
static void mutate_and_check(const char *src, size_t len, char *work, size_t work_cap,
                             size_t *accepted) {
  size_t n = len;
  memcpy(work, src, len);
  uint32_t r = next_random();
  size_t at = n ? next_random() % n : 0;
  switch (r % 6) {
    case 0:  // flip a bit
      if (n) {
        work[at] = (char)(work[at] ^ (1u << (next_random() % 8)));
      }
      break;
    case 1:  // set a byte to a random value
      if (n) {
        work[at] = (char)(next_random() & 0xFF);
      }
      break;
    case 2:  // delete a byte
      if (n) {
        memmove(work + at, work + at + 1, n - at - 1);
        --n;
      }
      break;
    case 3:  // insert a byte
      if (n + 1 <= work_cap) {
        memmove(work + at + 1, work + at, n - at);
        work[at] = (char)(next_random() & 0xFF);
        ++n;
      }
      break;
    case 4:  // truncate
      n = at;
      break;
    default:  // a structural character in the wrong place
    {
      static const char kStructural[] = "{}[]\",:\\-.eE0123456789 tfn";
      if (n) {
        work[at] = kStructural[next_random() % (sizeof(kStructural) - 1)];
      }
      break;
    }
  }
  check_one(work, n, accepted);
}

static void mutate_document(const char *text, size_t len, size_t *accepted) {
  size_t cap = len + 8;
  char *work = (char *)malloc(cap);
  TEST_ASSERT_NOT_NULL(work);
  for (int i = 0; i < MUTATIONS_PER_DOCUMENT; ++i) {
    mutate_and_check(text, len, work, cap, accepted);
  }
  // Every prefix, too: each truncation point of a valid page.
  for (size_t cut = 0; cut <= len; ++cut) {
    check_one(text, cut, accepted);
  }
  free(work);
}

// BEHAVIOR: PAGEDEF-007
static void test_mutated_samples_never_misbehave(void) {
  g_rng = 12345u;
  size_t accepted = 0;
  for (size_t i = 0; i < sizeof(kSamples) / sizeof(kSamples[0]); ++i) {
    // The sample itself is valid.
    size_t before = accepted;
    check_one(kSamples[i], strlen(kSamples[i]), &accepted);
    TEST_ASSERT_EQUAL_size_t(before + 1, accepted);
    mutate_document(kSamples[i], strlen(kSamples[i]), &accepted);
  }
  // Some mutations keep a page valid (a changed digit); a parser that rejects
  // everything would be wrong too.
  TEST_ASSERT_TRUE(accepted > 3);
}

// BEHAVIOR: PAGEDEF-007
static void test_mutated_corpus_pages_never_misbehave(void) {
  g_rng = 987654321u;
  size_t accepted = 0;
  for (size_t i = 0; kPageDefValidFiles[i]; ++i) {
    FILE *f = fopen(kPageDefValidFiles[i], "rb");
    TEST_ASSERT_NOT_NULL_MESSAGE(f, kPageDefValidFiles[i]);
    static char text[PAGE_DEF_MAX_BYTES + 16];
    size_t len = fread(text, 1, sizeof(text), f);
    fclose(f);
    TEST_ASSERT_TRUE(len <= PAGE_DEF_MAX_BYTES);
    mutate_document(text, len, &accepted);
  }
  (void)accepted;
}

// BEHAVIOR: PAGEDEF-007
static void test_arbitrary_bytes_never_misbehave(void) {
  g_rng = 2024u;
  size_t accepted = 0;
  char buf[200];
  for (int i = 0; i < 3000; ++i) {
    size_t len = next_random() % sizeof(buf);
    for (size_t k = 0; k < len; ++k) {
      buf[k] = (char)(next_random() & 0xFF);
    }
    check_one(buf, len, &accepted);
  }
  // Random text drawn from JSON-ish characters gets deeper into the parser.
  static const char kAlphabet[] = "{}[]\":,0123456789.-+eE \ttruefalsnvio\\u\xC3\xA9";
  for (int i = 0; i < 3000; ++i) {
    size_t len = next_random() % sizeof(buf);
    for (size_t k = 0; k < len; ++k) {
      buf[k] = kAlphabet[next_random() % (sizeof(kAlphabet) - 1)];
    }
    check_one(buf, len, &accepted);
  }
  // Over the size limit, and exactly at it.
  static char big[PAGE_DEF_MAX_BYTES + 2];
  memset(big, ' ', sizeof(big));
  check_one(big, PAGE_DEF_MAX_BYTES, &accepted);
  check_one(big, PAGE_DEF_MAX_BYTES + 1, &accepted);
  memset(big, '[', sizeof(big));  // deep nesting is not recursion here
  check_one(big, PAGE_DEF_MAX_BYTES, &accepted);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_mutated_samples_never_misbehave);
  RUN_TEST(test_mutated_corpus_pages_never_misbehave);
  RUN_TEST(test_arbitrary_bytes_never_misbehave);
  (void)kPageDefInvalidFiles;
  return UNITY_END();
}
