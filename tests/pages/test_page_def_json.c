// Tests for page_def_json.c: the strict parser/validator of the page definition
// JSON (schema v1). Cases are small inline documents; the shared corpus under
// tests/data/pages/ is replayed by test_corpus_matches_expectations().
//
// In the documents below a single quote stands for a double quote (q() converts
// it), so the JSON stays readable.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "page_def_corpus.h"
#include "page_def_json.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static page_def_t g_page;
static page_def_error_t g_err;

// Converts ' to " into a static buffer (valid until the next call).
static const char *q(const char *s) {
  static char ring[4][PAGE_DEF_MAX_BYTES + 512];  // a few results can be alive at once
  static unsigned next;
  char *buf = ring[next++ % 4];
  size_t n = strlen(s);
  TEST_ASSERT_TRUE(n < sizeof(ring[0]));
  for (size_t i = 0; i <= n; ++i) {
    buf[i] = s[i] == '\'' ? '"' : s[i];
  }
  return buf;
}

static bool parse_text(const char *json) {
  return page_def_parse(json, strlen(json), &g_page, &g_err);
}

static bool parse_q(const char *json) {
  return parse_text(q(json));
}

// Asserts a rejection with this code at this path ("" = the document), and that the
// detail is one short line.
static void check_err(const char *what, page_def_error_code_t code, const char *path) {
  char msg[160];
  snprintf(msg, sizeof(msg), "%s: got %s at '%s' (%s)", what, page_def_error_code_name(g_err.code),
           g_err.path, g_err.detail);
  TEST_ASSERT_EQUAL_STRING_MESSAGE(page_def_error_code_name(code),
                                   page_def_error_code_name(g_err.code), msg);
  TEST_ASSERT_EQUAL_STRING_MESSAGE(path, g_err.path, msg);
  TEST_ASSERT_TRUE_MESSAGE(strlen(g_err.detail) > 0 && strlen(g_err.detail) < 64, msg);
  TEST_ASSERT_NULL_MESSAGE(strchr(g_err.detail, '\n'), msg);
}

static void expect_text(const char *json, page_def_error_code_t code, const char *path) {
  TEST_ASSERT_FALSE_MESSAGE(parse_text(json), json);
  check_err(json, code, path);
}

static void expect(const char *json, page_def_error_code_t code, const char *path) {
  expect_text(q(json), code, path);
}

static void expect_ok(const char *json) {
  bool ok = parse_q(json);
  char msg[160];
  snprintf(msg, sizeof(msg), "%s -> %s at '%s' (%s)", json, page_def_error_code_name(g_err.code),
           g_err.path, g_err.detail);
  TEST_ASSERT_TRUE_MESSAGE(ok, msg);
  TEST_ASSERT_EQUAL_INT(PAGE_DEF_OK, g_err.code);
}

// --- document pieces ---------------------------------------------------------------------

#define PAGE_OPEN \
  "{'version':1,'order':10,'landscape':{'grid':[8,4]},'portrait':{'grid':[4,8]},'widgets':["
#define PAGE_CLOSE "]}"
#define LAND "'landscape':{'at':[0,0],'size':[2,1]}"
#define PORT "'portrait':{'at':[0,0],'size':[2,1]}"
#define LAYOUTS LAND "," PORT
#define NUM_MEMBERS "'type':'numeric','topic':'/A','label':'L','decimals':2"

// A one-widget page whose widget is `members` (without the braces).
static char *one_widget_doc(const char *members) {
  static char doc[2048];
  snprintf(doc, sizeof(doc), "%s{%s}%s", PAGE_OPEN, members, PAGE_CLOSE);
  return doc;
}

static void expect_widget_err(const char *members, page_def_error_code_t code, const char *path) {
  expect(one_widget_doc(members), code, path);
}

static void expect_widget_ok(const char *members) {
  expect_ok(one_widget_doc(members));
}

// A complete numeric widget with these extra members (leading comma included).
static void expect_numeric_err(const char *extra, page_def_error_code_t code, const char *path) {
  char m[1024];
  snprintf(m, sizeof(m), NUM_MEMBERS "," LAYOUTS "%s", extra);
  expect_widget_err(m, code, path);
}

// A document of exactly `total` bytes: a valid page padded with trailing spaces.
static char *padded_doc(size_t total) {
  static char doc[PAGE_DEF_MAX_BYTES + 64];
  const char *base = q(PAGE_OPEN "{" NUM_MEMBERS "," LAYOUTS "}" PAGE_CLOSE);
  size_t n = strlen(base);
  TEST_ASSERT_TRUE(n <= total && total < sizeof(doc));
  memcpy(doc, base, n);
  memset(doc + n, ' ', total - n);
  doc[total] = '\0';
  return doc;
}

// --- PAGEDEF-001: strict JSON ------------------------------------------------------------

// BEHAVIOR: PAGEDEF-001
static void test_empty_and_blank_documents_are_syntax_errors(void) {
  expect_text("", PAGE_DEF_ERR_SYNTAX, "");
  expect_text("   \n\t ", PAGE_DEF_ERR_SYNTAX, "");
  expect_text("\xEF\xBB\xBF", PAGE_DEF_ERR_SYNTAX, "");
  expect_text("@", PAGE_DEF_ERR_SYNTAX, "");
}

// BEHAVIOR: PAGEDEF-001, PAGEDEF-002
static void test_root_must_be_an_object(void) {
  expect_text("[]", PAGE_DEF_ERR_WRONG_TYPE, "");
  expect_text("5", PAGE_DEF_ERR_WRONG_TYPE, "");
  expect_text("\"x\"", PAGE_DEF_ERR_WRONG_TYPE, "");
  expect_text("null", PAGE_DEF_ERR_WRONG_TYPE, "");
}

// BEHAVIOR: PAGEDEF-001
static void test_trailing_data_and_structure_errors_are_syntax(void) {
  expect(PAGE_OPEN "{" NUM_MEMBERS "," LAYOUTS "}" PAGE_CLOSE " x", PAGE_DEF_ERR_SYNTAX, "");
  expect(PAGE_OPEN "{" NUM_MEMBERS "," LAYOUTS "}" PAGE_CLOSE "{}", PAGE_DEF_ERR_SYNTAX, "");
  expect("{'version':1,}", PAGE_DEF_ERR_SYNTAX, "");
  expect("{'version' 1}", PAGE_DEF_ERR_SYNTAX, "version");
  expect("{'version':1 'order':2}", PAGE_DEF_ERR_SYNTAX, "");
  expect("{'version':1", PAGE_DEF_ERR_SYNTAX, "");
  expect("{'version':", PAGE_DEF_ERR_SYNTAX, "version");
  expect("{'version", PAGE_DEF_ERR_SYNTAX, "");
  expect("{version:1}", PAGE_DEF_ERR_SYNTAX, "");
  expect("{'version':1,'order':[1,2,]}", PAGE_DEF_ERR_WRONG_TYPE, "order");
  expect("{'landscape':{'grid':[1,2,]}}", PAGE_DEF_ERR_SYNTAX, "landscape.grid");
  expect("{'hidden':tru}", PAGE_DEF_ERR_SYNTAX, "hidden");
  expect("{'hidden':truex}", PAGE_DEF_ERR_SYNTAX, "");
}

// BEHAVIOR: PAGEDEF-001
static void test_the_number_grammar_is_strict(void) {
  const char *bad[] = {"+1", ".5", "01", "1.", "1e", "1e+", "-", "-a", "--1", "NaN", "Infinity"};
  for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
    char doc[64];
    snprintf(doc, sizeof(doc), "{\"order\":%s}", bad[i]);
    char msg[80];
    TEST_ASSERT_FALSE(parse_text(doc));
    snprintf(msg, sizeof(msg), "%s", doc);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("syntax", page_def_error_code_name(g_err.code), msg);
  }
  // Well-formed numbers that are the wrong sort of number are other errors.
  expect("{'order':-0}", PAGE_DEF_ERR_MISSING, "version");
  expect("{'order':1E2}", PAGE_DEF_ERR_NOT_INTEGER, "order");
  expect("{'order':0e0}", PAGE_DEF_ERR_NOT_INTEGER, "order");
}

// BEHAVIOR: PAGEDEF-001
static void test_string_escape_and_utf8_errors_are_bad_string(void) {
  const char *labels[] = {
      "'a\tb'",                // raw control character
      "'a\nb'",                // raw newline
      "'a\\qb'",               // unknown escape
      "'a\\u00'",              // short \u escape
      "'a\\u00zzb'",           // non-hex \u escape
      "'a\\u0000b'",           // \u0000
      "'a\\u0001b'",           // a decoded control character
      "'a\\nb'",               // \n decodes to a control character
      "'a\\ud800b'",           // lone high surrogate
      "'a\\udc00b'",           // lone low surrogate
      "'a\\ud800\\u0041b'",    // high surrogate followed by a non-surrogate
      "'a\\ud800\\ud800b'",    // high surrogate followed by a high one
      "'a\xC0\x80z'",          // overlong NUL
      "'a\xC1\xBFz'",          // overlong
      "'a\xE0\x80\x80z'",      // overlong 3-byte
      "'a\xED\xA0\x80z'",      // an encoded surrogate
      "'a\xF4\x90\x80\x80z'",  // above U+10FFFF
      "'a\xF5\x80\x80\x80z'",  // invalid lead byte
      "'a\x80z'",              // stray continuation byte
      "'a\xC3z'",              // truncated sequence
      "'a\xE2\x82z'",          // truncated sequence
  };
  for (size_t i = 0; i < sizeof(labels) / sizeof(labels[0]); ++i) {
    char m[200];
    snprintf(m, sizeof(m), "'type':'string','topic':'/A','label':%s," LAYOUTS, labels[i]);
    TEST_ASSERT_FALSE(parse_text(q(one_widget_doc(m))));
    char msg[100];
    snprintf(msg, sizeof(msg), "label #%u", (unsigned)i);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("bad_string", page_def_error_code_name(g_err.code), msg);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("widgets[0].label", g_err.path, msg);
  }
  // A key is decoded with the same rules.
  expect("{'ver\\u0000sion':1}", PAGE_DEF_ERR_BAD_STRING, "");
}

// A document that is exactly a string ends inside it: that is a syntax error, and a
// string cut off inside a multi-byte character is bad UTF-8 only if the document goes on.
// BEHAVIOR: PAGEDEF-001
static void test_unterminated_string_is_syntax(void) {
  expect("{'order':1,'widgets':[{'type':'str", PAGE_DEF_ERR_SYNTAX, "widgets[0].type");
  expect("{'order':1,'widgets':[{'type':'str\\", PAGE_DEF_ERR_SYNTAX, "widgets[0].type");
}

// BEHAVIOR: PAGEDEF-001
static void test_valid_strings_are_decoded(void) {
  // 'é' as an escape (either hex case), a raw 'é', a surrogate pair (U+1F600), an
  // escaped slash, quote and backslash: all in one label.
  expect_widget_ok(
      "'type':'string','topic':'/A','label':'\\u00e9\\u00C9\xC3\xA9\\ud83d\\ude00\\/"
      "\\\"\\\\'," LAYOUTS);
  const char *want = "\xC3\xA9\xC3\x89\xC3\xA9\xF0\x9F\x98\x80/\"\\";
  TEST_ASSERT_EQUAL_STRING(want, g_page.widgets[0].label);
  // A raw 4-byte character and a hex-escaped key.
  expect_widget_ok("'type':'string','topic':'/A','label':'\xF0\x9F\x98\x80'," LAYOUTS);
  TEST_ASSERT_EQUAL_STRING("\xF0\x9F\x98\x80", g_page.widgets[0].label);
  expect_ok(
      "{'v\\u0065rsion':1,'order':1,'landscape':{'grid':[1,1]},'portrait':'same','widgets':["
      "{'type':'can_status','label':'C','landscape':{'at':[0,0],'size':[1,1]}}]}");
}

// BEHAVIOR: PAGEDEF-001
static void test_a_leading_bom_is_skipped(void) {
  char doc[512];
  snprintf(doc, sizeof(doc), "\xEF\xBB\xBF%s",
           q(PAGE_OPEN "{" NUM_MEMBERS "," LAYOUTS "}" PAGE_CLOSE));
  TEST_ASSERT_TRUE(parse_text(doc));
  // Only one, and only at the start.
  snprintf(doc, sizeof(doc), "\xEF\xBB\xBF\xEF\xBB\xBF%s", "{}");
  expect_text(doc, PAGE_DEF_ERR_SYNTAX, "");
  expect_text("{} \xEF\xBB\xBF", PAGE_DEF_ERR_SYNTAX, "");
}

// BEHAVIOR: PAGEDEF-001
static void test_exactly_8000_bytes_are_read_and_8001_are_too_large(void) {
  TEST_ASSERT_TRUE(parse_text(padded_doc(PAGE_DEF_MAX_BYTES)));
  const char *over = padded_doc(PAGE_DEF_MAX_BYTES + 1);
  TEST_ASSERT_FALSE(page_def_parse(over, PAGE_DEF_MAX_BYTES + 1, &g_page, &g_err));
  check_err("8001", PAGE_DEF_ERR_TOO_LARGE, "");
  // Checked before anything else, even when the text is not JSON at all.
  static char junk[PAGE_DEF_MAX_BYTES + 100];
  memset(junk, '@', sizeof(junk));
  TEST_ASSERT_FALSE(page_def_parse(junk, PAGE_DEF_MAX_BYTES + 1, &g_page, &g_err));
  check_err("junk", PAGE_DEF_ERR_TOO_LARGE, "");
  // The limit counts the BOM and whitespace.
  char *exact = padded_doc(PAGE_DEF_MAX_BYTES - 3);
  static char with_bom[PAGE_DEF_MAX_BYTES + 8];
  memcpy(with_bom, "\xEF\xBB\xBF", 3);
  memcpy(with_bom + 3, exact, PAGE_DEF_MAX_BYTES - 3);
  TEST_ASSERT_TRUE(page_def_parse(with_bom, PAGE_DEF_MAX_BYTES, &g_page, &g_err));
  TEST_ASSERT_FALSE(page_def_parse(with_bom, PAGE_DEF_MAX_BYTES + 1, &g_page, &g_err));
}

// BEHAVIOR: PAGEDEF-001
static void test_parse_reads_only_len_bytes(void) {
  // A valid document followed by garbage that is not part of it.
  char doc[512];
  const char *page = q(PAGE_OPEN "{" NUM_MEMBERS "," LAYOUTS "}" PAGE_CLOSE);
  snprintf(doc, sizeof(doc), "%s@@@@", page);
  TEST_ASSERT_TRUE(page_def_parse(doc, strlen(page), &g_page, &g_err));
  // The same text cut short is an error, not a read of what follows.
  TEST_ASSERT_FALSE(page_def_parse(doc, strlen(page) - 1, &g_page, &g_err));
}

// --- parsed values -----------------------------------------------------------------------

static const char kFullPage[] =
    "{'version':1,'order':-5,'hidden':true,"
    "'landscape':{'grid':[8,4]},'portrait':{'grid':[4,8]},'widgets':["
    "{'type':'boolean','topic':'/B','label':'Flag','invert':true,"
    "'landscape':{'at':[0,0],'size':[1,1]},'portrait':{'at':[3,7],'size':[1,1]}},"
    "{'type':'numeric','topic':'/N','label':'Dist','decimals':3,'unit':' m',"
    "'landscape':{'at':[1,0],'size':[2,1]},'portrait':{'at':[0,1],'size':[4,1]}},"
    "{'type':'number_bar','topic':'/Bar','label':'Bar','decimals':0,'min':-12.5,'max':1e3,"
    "'landscape':{'at':[0,1],'size':[8,1]},'portrait':{'at':[0,2],'size':[4,2]}},"
    "{'type':'can_status','label':'CAN',"
    "'landscape':{'at':[0,2],'size':[1,2]},'portrait':{'at':[0,4],'size':[2,2]}}"
    "]}";

// BEHAVIOR: PAGEDEF-003, PAGEDEF-004
static void test_parsed_field_values(void) {
  expect_ok(kFullPage);
  const page_def_t *p = &g_page;
  TEST_ASSERT_EQUAL_INT(-5, p->order);
  TEST_ASSERT_TRUE(p->hidden);
  TEST_ASSERT_EQUAL_UINT8(8, p->grid_cols);
  TEST_ASSERT_EQUAL_UINT8(4, p->grid_rows);
  TEST_ASSERT_FALSE(p->portrait_same);
  TEST_ASSERT_EQUAL_UINT8(4, p->portrait_grid_cols);
  TEST_ASSERT_EQUAL_UINT8(8, p->portrait_grid_rows);
  TEST_ASSERT_EQUAL_UINT8(4, p->widget_count);

  const page_def_widget_t *w = &p->widgets[0];
  TEST_ASSERT_EQUAL_INT(PAGE_DEF_KIND_BOOLEAN, w->kind);
  TEST_ASSERT_EQUAL_STRING("/B", w->topic);
  TEST_ASSERT_EQUAL_STRING("Flag", w->label);
  TEST_ASSERT_EQUAL_STRING("", w->unit);
  TEST_ASSERT_TRUE(w->invert);
  TEST_ASSERT_FALSE(w->has_range);
  TEST_ASSERT_EQUAL_INT(-1, w->decimals);
  TEST_ASSERT_EQUAL_UINT8(0, w->landscape.col);
  TEST_ASSERT_EQUAL_UINT8(1, w->landscape.col_span);
  TEST_ASSERT_EQUAL_UINT8(3, w->portrait.col);
  TEST_ASSERT_EQUAL_UINT8(7, w->portrait.row);

  w = &p->widgets[1];
  TEST_ASSERT_EQUAL_INT(PAGE_DEF_KIND_NUMERIC, w->kind);
  TEST_ASSERT_EQUAL_STRING(" m", w->unit);
  TEST_ASSERT_EQUAL_INT(3, w->decimals);
  TEST_ASSERT_FALSE(w->invert);
  TEST_ASSERT_EQUAL_UINT8(1, w->landscape.col);
  TEST_ASSERT_EQUAL_UINT8(2, w->landscape.col_span);
  TEST_ASSERT_EQUAL_UINT8(1, w->portrait.row);
  TEST_ASSERT_EQUAL_UINT8(4, w->portrait.col_span);

  w = &p->widgets[2];
  TEST_ASSERT_EQUAL_INT(PAGE_DEF_KIND_NUMBER_BAR, w->kind);
  TEST_ASSERT_TRUE(w->has_range);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, -12.5, w->min);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 1000.0, w->max);
  TEST_ASSERT_EQUAL_INT(0, w->decimals);

  w = &p->widgets[3];
  TEST_ASSERT_EQUAL_INT(PAGE_DEF_KIND_CAN_STATUS, w->kind);
  TEST_ASSERT_EQUAL_STRING("", w->topic);
  TEST_ASSERT_EQUAL_STRING("CAN", w->label);
  TEST_ASSERT_EQUAL_UINT8(2, w->landscape.row_span);
}

static double parse_gauge_min(const char *literal) {
  char m[400];
  snprintf(
      m, sizeof(m),
      "'type':'radial_gauge','topic':'/G','label':'G','decimals':1,'min':%s,'max':1e308," LAYOUTS,
      literal);
  expect_widget_ok(m);
  return g_page.widgets[0].min;
}

// Relative error of a parsed double against its exact value.
static void check_close(double want, double got) {
  double tol = (want < 0 ? -want : want) * 1e-9;
  TEST_ASSERT_DOUBLE_WITHIN(tol, want, got);
}

// BEHAVIOR: PAGEDEF-004
static void test_doubles_are_parsed_without_strtod(void) {
  check_close(0.1, parse_gauge_min("0.1"));
  check_close(-12.5, parse_gauge_min("-12.5"));
  check_close(1000.0, parse_gauge_min("1e3"));
  check_close(0.025, parse_gauge_min("2.5E-2"));
  check_close(1.5e10, parse_gauge_min("1.5e+10"));
  check_close(123456789.125, parse_gauge_min("123456789.125"));
  check_close(0.000123, parse_gauge_min("0.000123"));
  check_close(-3.0, parse_gauge_min("-3"));
  check_close(1e-300, parse_gauge_min("1e-300"));
  check_close(1.7976931348623157e308 / 10, parse_gauge_min("1.7976931348623157e307"));
  // Many digits (more than the significand holds) keep their magnitude.
  check_close(123456789012345678901234567890.0, parse_gauge_min("123456789012345678901234567890"));
  check_close(0.1234567890123456789012345, parse_gauge_min("0.1234567890123456789012345"));
  TEST_ASSERT_EQUAL_DOUBLE(0.0, parse_gauge_min("0"));
  TEST_ASSERT_EQUAL_DOUBLE(0.0, parse_gauge_min("-0.0"));
  TEST_ASSERT_EQUAL_DOUBLE(0.0, parse_gauge_min("1e-999999999999"));  // underflows to zero
}

// BEHAVIOR: PAGEDEF-002, PAGEDEF-004
static void test_ranges_and_saturation_of_integers(void) {
  expect("{'version':1,'order':1000}", PAGE_DEF_ERR_MISSING, "landscape");
  expect("{'version':1,'order':-1000}", PAGE_DEF_ERR_MISSING, "landscape");
  expect("{'version':1,'order':1001}", PAGE_DEF_ERR_OUT_OF_RANGE, "order");
  expect("{'version':1,'order':-1001}", PAGE_DEF_ERR_OUT_OF_RANGE, "order");
  expect("{'order':99999999999999999999999}", PAGE_DEF_ERR_OUT_OF_RANGE, "order");
  expect("{'order':-99999999999999999999999}", PAGE_DEF_ERR_OUT_OF_RANGE, "order");
  expect("{'order':4294967297}", PAGE_DEF_ERR_OUT_OF_RANGE, "order");  // would wrap to 1
  expect("{'order':2147483648}", PAGE_DEF_ERR_OUT_OF_RANGE, "order");
  expect("{'order':-2147483649}", PAGE_DEF_ERR_OUT_OF_RANGE, "order");
  expect("{'order':1.0}", PAGE_DEF_ERR_NOT_INTEGER, "order");
  expect("{'order':2.0}", PAGE_DEF_ERR_NOT_INTEGER, "order");
  expect("{'order':1e1}", PAGE_DEF_ERR_NOT_INTEGER, "order");
  expect("{'order':1e999}", PAGE_DEF_ERR_NOT_INTEGER, "order");
  expect("{'order':-0}", PAGE_DEF_ERR_MISSING, "version");  // -0 is the integer 0
  expect("{'landscape':{'grid':[99999999999,1]}}", PAGE_DEF_ERR_OUT_OF_RANGE, "landscape.grid[0]");
  expect("{'landscape':{'grid':[1,-99999999999]}}", PAGE_DEF_ERR_OUT_OF_RANGE, "landscape.grid[1]");
  TEST_ASSERT_NOT_NULL(strstr(g_err.detail, "out of range"));
}

// --- PAGEDEF-002: structure --------------------------------------------------------------

// BEHAVIOR: PAGEDEF-002
static void test_unknown_keys(void) {
  expect("{'color':1}", PAGE_DEF_ERR_UNKNOWN_KEY, "color");
  expect("{'Version':1}", PAGE_DEF_ERR_UNKNOWN_KEY, "Version");  // case-sensitive
  expect("{'landscape':{'grid':[1,1],'rows':2}}", PAGE_DEF_ERR_UNKNOWN_KEY, "landscape.rows");
  expect("{'portrait':{'grid':[1,1],'x':2}}", PAGE_DEF_ERR_UNKNOWN_KEY, "portrait.x");
  expect_numeric_err(",'decimal':2", PAGE_DEF_ERR_UNKNOWN_KEY, "widgets[0].decimal");
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':[0,0],'size':[1,1],'z':1}",
                    PAGE_DEF_ERR_UNKNOWN_KEY, "widgets[0].landscape.z");
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':[0,0],'size':[1,1]},'portrait':{'span':1}",
                    PAGE_DEF_ERR_UNKNOWN_KEY, "widgets[0].portrait.span");
  // The key's own text reaches the path, cut on a character boundary when long.
  char longkey[80] = "{'", want23[24];
  memset(longkey + 2, 'a', 60);
  strcpy(longkey + 62, "':1}");
  memset(want23, 'a', 23);
  want23[23] = '\0';
  expect(longkey, PAGE_DEF_ERR_UNKNOWN_KEY, want23);
  expect("{'\xC3\xA9\xC3\xA9':1}", PAGE_DEF_ERR_UNKNOWN_KEY, "\xC3\xA9\xC3\xA9");
}

// BEHAVIOR: PAGEDEF-002
static void test_duplicate_keys(void) {
  expect("{'order':1,'order':2}", PAGE_DEF_ERR_DUPLICATE_KEY, "order");
  expect("{'hidden':true,'order':1,'hidden':false}", PAGE_DEF_ERR_DUPLICATE_KEY, "hidden");
  expect("{'landscape':{'grid':[1,1],'grid':[2,2]}}", PAGE_DEF_ERR_DUPLICATE_KEY, "landscape.grid");
  expect_numeric_err(",'label':'M'", PAGE_DEF_ERR_DUPLICATE_KEY, "widgets[0].label");
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':[0,0],'at':[1,1]}", PAGE_DEF_ERR_DUPLICATE_KEY,
                    "widgets[0].landscape.at");
  // A repeated name is a duplicate even if its two spellings differ only by escapes.
  expect("{'order':1,'ord\\u0065r':2}", PAGE_DEF_ERR_DUPLICATE_KEY, "order");
}

// BEHAVIOR: PAGEDEF-002
static void test_wrong_types(void) {
  expect("{'version':'1'}", PAGE_DEF_ERR_WRONG_TYPE, "version");
  expect("{'version':null}", PAGE_DEF_ERR_WRONG_TYPE, "version");
  expect("{'version':true}", PAGE_DEF_ERR_WRONG_TYPE, "version");
  expect("{'version':[1]}", PAGE_DEF_ERR_WRONG_TYPE, "version");
  expect("{'version':{}}", PAGE_DEF_ERR_WRONG_TYPE, "version");
  expect("{'order':false}", PAGE_DEF_ERR_WRONG_TYPE, "order");
  expect("{'hidden':1}", PAGE_DEF_ERR_WRONG_TYPE, "hidden");
  expect("{'hidden':'true'}", PAGE_DEF_ERR_WRONG_TYPE, "hidden");
  expect("{'hidden':null}", PAGE_DEF_ERR_WRONG_TYPE, "hidden");
  expect("{'landscape':[8,4]}", PAGE_DEF_ERR_WRONG_TYPE, "landscape");
  expect("{'landscape':'same'}", PAGE_DEF_ERR_WRONG_TYPE, "landscape");
  expect("{'landscape':{'grid':'8x4'}}", PAGE_DEF_ERR_WRONG_TYPE, "landscape.grid");
  expect("{'landscape':{'grid':[8,'4']}}", PAGE_DEF_ERR_WRONG_TYPE, "landscape.grid[1]");
  expect("{'landscape':{'grid':[null,4]}}", PAGE_DEF_ERR_WRONG_TYPE, "landscape.grid[0]");
  expect("{'portrait':5}", PAGE_DEF_ERR_WRONG_TYPE, "portrait");
  expect("{'portrait':null}", PAGE_DEF_ERR_WRONG_TYPE, "portrait");
  expect("{'portrait':['same']}", PAGE_DEF_ERR_WRONG_TYPE, "portrait");
  expect("{'widgets':{}}", PAGE_DEF_ERR_WRONG_TYPE, "widgets");
  expect("{'widgets':[5]}", PAGE_DEF_ERR_WRONG_TYPE, "widgets[0]");
  expect("{'widgets':[null]}", PAGE_DEF_ERR_WRONG_TYPE, "widgets[0]");
  expect("{'widgets':[{'type':5}]}", PAGE_DEF_ERR_WRONG_TYPE, "widgets[0].type");
  expect_numeric_err(",'unit':5", PAGE_DEF_ERR_WRONG_TYPE, "widgets[0].unit");
  expect_widget_err(NUM_MEMBERS ",'landscape':[0,0]", PAGE_DEF_ERR_WRONG_TYPE,
                    "widgets[0].landscape");
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':{},'size':[1,1]}", PAGE_DEF_ERR_WRONG_TYPE,
                    "widgets[0].landscape.at");
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':[0,0],'size':[1,'1']}", PAGE_DEF_ERR_WRONG_TYPE,
                    "widgets[0].landscape.size[1]");
  expect_widget_err("'type':'boolean','topic':'/A','label':'L','invert':0," LAYOUTS,
                    PAGE_DEF_ERR_WRONG_TYPE, "widgets[0].invert");
  expect_widget_err(
      "'type':'number_bar','topic':'/A','label':'L','decimals':1,'min':'0','max':1," LAYOUTS,
      PAGE_DEF_ERR_WRONG_TYPE, "widgets[0].min");
  expect_widget_err("'type':'numeric','topic':'/A','label':'L','decimals':null," LAYOUTS,
                    PAGE_DEF_ERR_WRONG_TYPE, "widgets[0].decimals");
}

// BEHAVIOR: PAGEDEF-002
static void test_required_page_members(void) {
  expect("{}", PAGE_DEF_ERR_MISSING, "version");
  expect("{'order':1,'landscape':{'grid':[1,1]},'portrait':'same','widgets':[]}",
         PAGE_DEF_ERR_MISSING, "version");
  expect("{'version':1,'landscape':{'grid':[1,1]},'portrait':'same','widgets':[]}",
         PAGE_DEF_ERR_MISSING, "order");
  expect("{'version':1,'order':1,'portrait':'same','widgets':[]}", PAGE_DEF_ERR_MISSING,
         "landscape");
  expect("{'version':1,'order':1,'landscape':{'grid':[1,1]},'widgets':[]}", PAGE_DEF_ERR_MISSING,
         "portrait");
  expect("{'version':1,'order':1,'landscape':{'grid':[1,1]},'portrait':'same'}",
         PAGE_DEF_ERR_MISSING, "widgets");
  expect("{'landscape':{}}", PAGE_DEF_ERR_MISSING, "landscape.grid");
  expect("{'portrait':{}}", PAGE_DEF_ERR_MISSING, "portrait.grid");
  expect("{'widgets':[{}]}", PAGE_DEF_ERR_MISSING, "widgets[0].type");
}

// BEHAVIOR: PAGEDEF-002
static void test_hidden_is_optional_and_defaults_to_false(void) {
  expect_ok(PAGE_OPEN "{" NUM_MEMBERS "," LAYOUTS "}" PAGE_CLOSE);
  TEST_ASSERT_FALSE(g_page.hidden);
  expect_ok(
      "{'version':1,'order':0,'hidden':true,'landscape':{'grid':[1,1]},'portrait':'same',"
      "'widgets':[{'type':'can_status','label':'C','landscape':{'at':[0,0],'size':[1,1]}}]}");
  TEST_ASSERT_TRUE(g_page.hidden);
}

// BEHAVIOR: PAGEDEF-002
static void test_version_must_be_1(void) {
  expect("{'version':2}", PAGE_DEF_ERR_UNSUPPORTED_VERSION, "version");
  TEST_ASSERT_NOT_NULL(strstr(g_err.detail, "version 2"));
  expect("{'version':0}", PAGE_DEF_ERR_UNSUPPORTED_VERSION, "version");
  expect("{'version':-1}", PAGE_DEF_ERR_UNSUPPORTED_VERSION, "version");
  expect("{'version':99999999999999}", PAGE_DEF_ERR_UNSUPPORTED_VERSION, "version");
  expect("{'version':1.0}", PAGE_DEF_ERR_NOT_INTEGER, "version");
  expect("{'version':'1'}", PAGE_DEF_ERR_WRONG_TYPE, "version");
}

// --- PAGEDEF-003: widget kinds -----------------------------------------------------------

// A minimal valid widget of each kind, in page_def_kind_t order.
static const char *const kMinimalWidgets[PAGE_DEF_KIND_COUNT] = {
    "'type':'boolean','topic':'/A','label':'L'",
    "'type':'numeric','topic':'/A','label':'L','decimals':1",
    "'type':'string','topic':'/A','label':'L'",
    "'type':'pose2d','topic':'/A','label':'L'",
    "'type':'voltage_view','topic':'/A','label':'L'",
    "'type':'number_bar','topic':'/A','label':'L','decimals':1,'min':0,'max':1",
    "'type':'radial_gauge','topic':'/A','label':'L','decimals':1,'min':0,'max':1",
    "'type':'match_time','topic':'/A','label':'L'",
    "'type':'color_view','topic':'/A','label':'L'",
    "'type':'command_button','topic':'/A','label':'L'",
    "'type':'selectable','topic':'/A','label':'L'",
    "'type':'button_group','topic':'/A','label':'L'",
    "'type':'toggle_switch','topic':'/A','label':'L'",
    "'type':'number_slider','topic':'/A','label':'L','decimals':1,'min':0,'max':1",
    "'type':'can_status','label':'L'",
    "'type':'canivore','label':'L'",
    "'type':'battery'",
    "'type':'eth0_ip'",
    "'type':'wifi_ip'",
    "'type':'team_number'",
    "'type':'radio_ssid'",
    "'type':'code_running'",
    "'type':'ds_connected'",
    "'type':'fms_connected'",
    "'type':'alert_count'",
    "'type':'usb_ok'",
    "'type':'rsl_ok'",
    "'type':'io_ok'",
    "'type':'i2c_ok'",
    "'type':'display_ok'",
    "'type':'imu_ok'",
    "'type':'io_status'",
    "'type':'usb_status'",
    "'type':'i2c_status'",
    "'type':'brownout_ok'",
    "'type':'io_link_ok'",
    "'type':'code_ready'",
    "'type':'watchdog_active'",
    "'type':'rail_3v3'",
    "'type':'io_rate'",
    "'type':'console_line'",
    "'type':'console_error'",
    "'type':'crash_info'",
    "'type':'fault_counts'",
    "'type':'imu_attitude'",
    "'type':'imu_motion'",
    "'type':'net_wlan0'",
    "'type':'net_eth0'",
    "'type':'can_fps'",
    "'type':'robot_info'",
    "'type':'mc_banks'",
};

static void check_kind_without_member(int kind, const char *member) {
  // Rebuilds the widget leaving out the member named `member` ("'topic'" etc.).
  char m[512];
  const char *src = kMinimalWidgets[kind];
  const char *at = strstr(src, member);
  TEST_ASSERT_NOT_NULL(at);
  const char *end = strchr(at, ',');
  size_t head = (size_t)(at - src);
  snprintf(m, sizeof(m), "%.*s%s," LAYOUTS, (int)head, src, end ? end + 1 : "");
  // Drop a trailing comma left by removing the last member.
  char *bad = strstr(m, ",,");
  if (bad) {
    memmove(bad, bad + 1, strlen(bad));
  }
  char doc[1024];
  snprintf(doc, sizeof(doc), "%s{%s}%s", PAGE_OPEN, m, PAGE_CLOSE);
  TEST_ASSERT_FALSE_MESSAGE(parse_q(doc), doc);
}

// BEHAVIOR: PAGEDEF-003
static void test_every_kind_parses_with_its_required_fields(void) {
  for (int k = 0; k < PAGE_DEF_KIND_COUNT; ++k) {
    char m[512];
    snprintf(m, sizeof(m), "%s," LAYOUTS, kMinimalWidgets[k]);
    expect_widget_ok(m);
    TEST_ASSERT_EQUAL_INT(k, g_page.widgets[0].kind);
    TEST_ASSERT_NOT_NULL(page_def_kind_name((page_def_kind_t)k));
  }
  TEST_ASSERT_EQUAL_STRING("number_slider", page_def_kind_name(PAGE_DEF_KIND_NUMBER_SLIDER));
  TEST_ASSERT_NULL(page_def_kind_name(PAGE_DEF_KIND_COUNT));
  TEST_ASSERT_NULL(page_def_kind_name((page_def_kind_t)-1));
}

// BEHAVIOR: PAGEDEF-003
static void test_a_missing_required_field_is_reported_at_its_own_path(void) {
  struct {
    int kind;
    const char *member;
    const char *path;
  } cases[] = {
      {PAGE_DEF_KIND_BOOLEAN, "'topic'", "widgets[0].topic"},
      {PAGE_DEF_KIND_BOOLEAN, "'label'", "widgets[0].label"},
      {PAGE_DEF_KIND_NUMERIC, "'decimals'", "widgets[0].decimals"},
      {PAGE_DEF_KIND_NUMBER_BAR, "'min'", "widgets[0].min"},
      {PAGE_DEF_KIND_NUMBER_BAR, "'max'", "widgets[0].max"},
      {PAGE_DEF_KIND_NUMBER_BAR, "'decimals'", "widgets[0].decimals"},
      {PAGE_DEF_KIND_RADIAL_GAUGE, "'min'", "widgets[0].min"},
      {PAGE_DEF_KIND_NUMBER_SLIDER, "'max'", "widgets[0].max"},
      {PAGE_DEF_KIND_COMMAND_BUTTON, "'topic'", "widgets[0].topic"},
      {PAGE_DEF_KIND_CAN_STATUS, "'label'", "widgets[0].label"},
      {PAGE_DEF_KIND_CANIVORE, "'label'", "widgets[0].label"},
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    check_kind_without_member(cases[i].kind, cases[i].member);
    check_err(cases[i].member, PAGE_DEF_ERR_MISSING, cases[i].path);
  }
  expect_widget_err("'topic':'/A','label':'L'," LAYOUTS, PAGE_DEF_ERR_MISSING, "widgets[0].type");
  TEST_ASSERT_NOT_NULL(strstr(g_err.detail, "required"));
  expect_widget_err("'type':'numeric','topic':'/A','label':'L'," LAYOUTS, PAGE_DEF_ERR_MISSING,
                    "widgets[0].decimals");
  TEST_ASSERT_NOT_NULL(strstr(g_err.detail, "numeric"));
}

// BEHAVIOR: PAGEDEF-003
static void test_a_field_the_kind_does_not_take_is_forbidden(void) {
  struct {
    int kind;
    const char *extra;
    const char *path;
  } cases[] = {
      {PAGE_DEF_KIND_BOOLEAN, ",'decimals':1", "widgets[0].decimals"},
      {PAGE_DEF_KIND_BOOLEAN, ",'unit':'m'", "widgets[0].unit"},
      {PAGE_DEF_KIND_BOOLEAN, ",'min':0", "widgets[0].min"},
      {PAGE_DEF_KIND_BOOLEAN, ",'max':0", "widgets[0].max"},
      {PAGE_DEF_KIND_NUMERIC, ",'invert':false", "widgets[0].invert"},
      {PAGE_DEF_KIND_NUMERIC, ",'min':0", "widgets[0].min"},
      {PAGE_DEF_KIND_STRING, ",'unit':'m'", "widgets[0].unit"},
      {PAGE_DEF_KIND_STRING, ",'decimals':1", "widgets[0].decimals"},
      {PAGE_DEF_KIND_POSE2D, ",'invert':true", "widgets[0].invert"},
      {PAGE_DEF_KIND_NUMBER_BAR, ",'invert':true", "widgets[0].invert"},
      {PAGE_DEF_KIND_MATCH_TIME, ",'decimals':0", "widgets[0].decimals"},
      {PAGE_DEF_KIND_COMMAND_BUTTON, ",'unit':'x'", "widgets[0].unit"},
      {PAGE_DEF_KIND_TOGGLE_SWITCH, ",'min':0,'max':1", "widgets[0].min"},
      {PAGE_DEF_KIND_CAN_STATUS, ",'topic':'/A'", "widgets[0].topic"},
      {PAGE_DEF_KIND_CAN_STATUS, ",'decimals':1", "widgets[0].decimals"},
      {PAGE_DEF_KIND_CANIVORE, ",'topic':'/A'", "widgets[0].topic"},
      {PAGE_DEF_KIND_CANIVORE, ",'decimals':1", "widgets[0].decimals"},
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    char m[600];
    snprintf(m, sizeof(m), "%s,%s%s", kMinimalWidgets[cases[i].kind], LAYOUTS, cases[i].extra);
    expect_widget_err(m, PAGE_DEF_ERR_FORBIDDEN, cases[i].path);
  }
  // The optional ones are accepted where they belong.
  expect_widget_ok("'type':'boolean','topic':'/A','label':'L','invert':false," LAYOUTS);
  expect_widget_ok("'type':'numeric','topic':'/A','label':'L','decimals':1,'unit':'m'," LAYOUTS);
  expect_widget_ok(
      "'type':'number_slider','topic':'/A','label':'L','decimals':1,'min':0,'max':2,"
      "'unit':'m'," LAYOUTS);
}

// BEHAVIOR: PAGEDEF-003, LOADER-008
static void test_a_preset_takes_no_topic_and_an_optional_label(void) {
  const page_def_kind_t presets[] = {
      PAGE_DEF_KIND_BATTERY,         PAGE_DEF_KIND_ETH0_IP,       PAGE_DEF_KIND_WIFI_IP,
      PAGE_DEF_KIND_TEAM_NUMBER,     PAGE_DEF_KIND_RADIO_SSID,    PAGE_DEF_KIND_CODE_RUNNING,
      PAGE_DEF_KIND_DS_CONNECTED,    PAGE_DEF_KIND_FMS_CONNECTED, PAGE_DEF_KIND_ALERT_COUNT,
      PAGE_DEF_KIND_USB_OK,          PAGE_DEF_KIND_RSL_OK,        PAGE_DEF_KIND_IO_OK,
      PAGE_DEF_KIND_I2C_OK,          PAGE_DEF_KIND_DISPLAY_OK,    PAGE_DEF_KIND_IMU_OK,
      PAGE_DEF_KIND_IO_STATUS,       PAGE_DEF_KIND_USB_STATUS,    PAGE_DEF_KIND_I2C_STATUS,
      PAGE_DEF_KIND_BROWNOUT_OK,     PAGE_DEF_KIND_IO_LINK_OK,    PAGE_DEF_KIND_CODE_READY,
      PAGE_DEF_KIND_WATCHDOG_ACTIVE, PAGE_DEF_KIND_RAIL_3V3,      PAGE_DEF_KIND_IO_RATE,
      PAGE_DEF_KIND_CONSOLE_LINE,    PAGE_DEF_KIND_CONSOLE_ERROR, PAGE_DEF_KIND_CRASH_INFO,
      PAGE_DEF_KIND_FAULT_COUNTS,    PAGE_DEF_KIND_IMU_ATTITUDE,  PAGE_DEF_KIND_IMU_MOTION,
      PAGE_DEF_KIND_NET_WLAN0,       PAGE_DEF_KIND_NET_ETH0,      PAGE_DEF_KIND_CAN_FPS,
      PAGE_DEF_KIND_ROBOT_INFO,      PAGE_DEF_KIND_MC_BANKS,
  };
  for (size_t i = 0; i < sizeof(presets) / sizeof(presets[0]); ++i) {
    const page_def_kind_t kind = presets[i];
    // No label: the kind's own name for it. A label of the widget's own is kept.
    char m[256];
    snprintf(m, sizeof(m), "'type':'%s'," LAYOUTS, page_def_kind_name(kind));
    expect_widget_ok(m);
    TEST_ASSERT_NOT_NULL(page_def_kind_default_label(kind));
    TEST_ASSERT_EQUAL_STRING(page_def_kind_default_label(kind), g_page.widgets[0].label);
    TEST_ASSERT_EQUAL_STRING("", g_page.widgets[0].topic);
    snprintf(m, sizeof(m), "'type':'%s','label':'Mine'," LAYOUTS, page_def_kind_name(kind));
    expect_widget_ok(m);
    TEST_ASSERT_EQUAL_STRING("Mine", g_page.widgets[0].label);
    // Nothing else is allowed: the board knows the source, so no topic, range, unit or decimals.
    snprintf(m, sizeof(m), "'type':'%s','topic':'/A'," LAYOUTS, page_def_kind_name(kind));
    expect_widget_err(m, PAGE_DEF_ERR_FORBIDDEN, "widgets[0].topic");
    snprintf(m, sizeof(m), "'type':'%s','unit':'V'," LAYOUTS, page_def_kind_name(kind));
    expect_widget_err(m, PAGE_DEF_ERR_FORBIDDEN, "widgets[0].unit");
    // An empty label is still an error, not "use the default".
    snprintf(m, sizeof(m), "'type':'%s','label':''," LAYOUTS, page_def_kind_name(kind));
    expect_widget_err(m, PAGE_DEF_ERR_BAD_LENGTH, "widgets[0].label");
  }
  TEST_ASSERT_NULL(page_def_kind_default_label(PAGE_DEF_KIND_NUMERIC));
  TEST_ASSERT_NULL(page_def_kind_default_label(PAGE_DEF_KIND_COUNT));
  TEST_ASSERT_EQUAL_INT(0, page_def_kind_member_use(PAGE_DEF_KIND_BATTERY, "topic"));
  TEST_ASSERT_EQUAL_INT(1, page_def_kind_member_use(PAGE_DEF_KIND_BATTERY, "label"));
}

// BEHAVIOR: PAGEDEF-003
static void test_unknown_and_builtin_only_kinds(void) {
  expect_widget_err("'type':'bogus','topic':'/A','label':'L'," LAYOUTS, PAGE_DEF_ERR_UNKNOWN_KIND,
                    "widgets[0].type");
  expect_widget_err("'type':'Numeric','topic':'/A','label':'L'," LAYOUTS, PAGE_DEF_ERR_UNKNOWN_KIND,
                    "widgets[0].type");
  expect_widget_err("'type':'','topic':'/A','label':'L'," LAYOUTS, PAGE_DEF_ERR_UNKNOWN_KIND,
                    "widgets[0].type");
  expect_widget_err(
      "'type':'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa','topic':'/A',"
      "'label':'L'," LAYOUTS,
      PAGE_DEF_ERR_UNKNOWN_KIND, "widgets[0].type");
  static const char *const builtin[] = {
      "local_text",     "controlword_bool",   "double_key_value",      "auto_selectable",
      "alerts_list",    "chassis_velocities", "swerve_chassis",        "field_map",
      "bandwidth_view", "connection_splash",  "safe_area_calibration", "camera_stream",
  };
  for (size_t i = 0; i < sizeof(builtin) / sizeof(builtin[0]); ++i) {
    char m[200];
    snprintf(m, sizeof(m), "'type':'%s','topic':'/A','label':'L',%s", builtin[i], LAYOUTS);
    expect_widget_err(m, PAGE_DEF_ERR_BUILTIN_ONLY, "widgets[0].type");
  }
  // Reported in text order: the type comes before the member that would be forbidden.
  expect_widget_err("'type':'swerve_chassis','decimals':9", PAGE_DEF_ERR_BUILTIN_ONLY,
                    "widgets[0].type");
}

// BEHAVIOR: PAGEDEF-003
static void test_widget_index_appears_in_the_path(void) {
  expect(PAGE_OPEN "{" NUM_MEMBERS "," LAYOUTS "},{" NUM_MEMBERS "," LAYOUTS ",'bad':1}" PAGE_CLOSE,
         PAGE_DEF_ERR_UNKNOWN_KEY, "widgets[1].bad");
}

// --- PAGEDEF-004: values -----------------------------------------------------------------

// BEHAVIOR: PAGEDEF-004
static void test_decimals_range(void) {
  const char *head = "'type':'numeric','topic':'/A','label':'L',";
  char m[300];
  for (int d = 0; d <= PAGE_DEF_DECIMALS_MAX; ++d) {
    snprintf(m, sizeof(m), "%s'decimals':%d," LAYOUTS, head, d);
    expect_widget_ok(m);
    TEST_ASSERT_EQUAL_INT(d, g_page.widgets[0].decimals);
  }
  snprintf(m, sizeof(m), "%s'decimals':7," LAYOUTS, head);
  expect_widget_err(m, PAGE_DEF_ERR_OUT_OF_RANGE, "widgets[0].decimals");
  snprintf(m, sizeof(m), "%s'decimals':-1," LAYOUTS, head);
  expect_widget_err(m, PAGE_DEF_ERR_OUT_OF_RANGE, "widgets[0].decimals");
  snprintf(m, sizeof(m), "%s'decimals':2.5," LAYOUTS, head);
  expect_widget_err(m, PAGE_DEF_ERR_NOT_INTEGER, "widgets[0].decimals");
  snprintf(m, sizeof(m), "%s'decimals':2.0," LAYOUTS, head);
  expect_widget_err(m, PAGE_DEF_ERR_NOT_INTEGER, "widgets[0].decimals");
  snprintf(m, sizeof(m), "%s'decimals':1e0," LAYOUTS, head);
  expect_widget_err(m, PAGE_DEF_ERR_NOT_INTEGER, "widgets[0].decimals");
}

static void repeat_text(char *dest, const char *unit, size_t count) {
  dest[0] = '\0';
  for (size_t i = 0; i < count; ++i) {
    strcat(dest, unit);
  }
}

static void expect_label(const char *label, page_def_error_code_t code) {
  char m[400];
  snprintf(m, sizeof(m), "'type':'string','topic':'/A','label':'%s'," LAYOUTS, label);
  if (code == PAGE_DEF_OK) {
    expect_widget_ok(m);
  } else {
    expect_widget_err(m, code, "widgets[0].label");
  }
}

// BEHAVIOR: PAGEDEF-004
static void test_string_lengths_are_utf8_bytes(void) {
  char text[200];
  // label: 31 bytes ok, 32 not, empty not.
  repeat_text(text, "a", 31);
  expect_label(text, PAGE_DEF_OK);
  repeat_text(text, "a", 32);
  expect_label(text, PAGE_DEF_ERR_BAD_LENGTH);
  TEST_ASSERT_NOT_NULL(strstr(g_err.detail, "32 bytes"));
  expect_label("", PAGE_DEF_ERR_BAD_LENGTH);
  // 15 two-byte characters (30 bytes) ok, 16 (32 bytes) not.
  repeat_text(text, "\xC3\xA9", 15);
  expect_label(text, PAGE_DEF_OK);
  repeat_text(text, "\xC3\xA9", 16);
  expect_label(text, PAGE_DEF_ERR_BAD_LENGTH);
  // An escaped character counts as the bytes it decodes to.
  repeat_text(text, "\\u00e9", 16);
  expect_label(text, PAGE_DEF_ERR_BAD_LENGTH);
  repeat_text(text, "\\u00e9", 15);
  expect_label(text, PAGE_DEF_OK);
  // Four-byte characters: 7 (28 bytes) ok, 8 (32) not.
  repeat_text(text, "\xF0\x9F\x98\x80", 7);
  expect_label(text, PAGE_DEF_OK);
  repeat_text(text, "\xF0\x9F\x98\x80", 8);
  expect_label(text, PAGE_DEF_ERR_BAD_LENGTH);
  // unit: 7 bytes ok, 8 not, empty not.
  const char *head = "'type':'numeric','topic':'/A','label':'L','decimals':1,";
  char m[300];
  snprintf(m, sizeof(m), "%s'unit':'1234567'," LAYOUTS, head);
  expect_widget_ok(m);
  TEST_ASSERT_EQUAL_STRING("1234567", g_page.widgets[0].unit);
  snprintf(m, sizeof(m), "%s'unit':'12345678'," LAYOUTS, head);
  expect_widget_err(m, PAGE_DEF_ERR_BAD_LENGTH, "widgets[0].unit");
  snprintf(m, sizeof(m), "%s'unit':''," LAYOUTS, head);
  expect_widget_err(m, PAGE_DEF_ERR_BAD_LENGTH, "widgets[0].unit");
  snprintf(m, sizeof(m), "%s'unit':'\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9'," LAYOUTS, head);
  expect_widget_err(m, PAGE_DEF_ERR_BAD_LENGTH, "widgets[0].unit");
}

// BEHAVIOR: PAGEDEF-004
static void test_topic_lengths(void) {
  char t63[64], t64[65], m[700];
  memset(t63, 'a', 63);
  t63[0] = '/';
  t63[63] = '\0';
  memset(t64, 'a', 64);
  t64[0] = '/';
  t64[64] = '\0';
  snprintf(m, sizeof(m), "'type':'string','topic':'%s','label':'L'," LAYOUTS, t63);
  expect_widget_ok(m);
  TEST_ASSERT_EQUAL_STRING(t63, g_page.widgets[0].topic);
  snprintf(m, sizeof(m), "'type':'string','topic':'%s','label':'L'," LAYOUTS, t64);
  expect_widget_err(m, PAGE_DEF_ERR_BAD_LENGTH, "widgets[0].topic");
  expect_widget_err("'type':'string','topic':'','label':'L'," LAYOUTS, PAGE_DEF_ERR_BAD_LENGTH,
                    "widgets[0].topic");
}

// BEHAVIOR: PAGEDEF-004
static void test_topic_characters(void) {
  expect_widget_err("'type':'string','topic':'/A\\\"B','label':'L'," LAYOUTS,
                    PAGE_DEF_ERR_BAD_TOPIC, "widgets[0].topic");
  TEST_ASSERT_NOT_NULL(strchr(g_err.detail, '"'));
  expect_widget_err("'type':'string','topic':'/A\\\\B','label':'L'," LAYOUTS,
                    PAGE_DEF_ERR_BAD_TOPIC, "widgets[0].topic");
  expect_widget_err("'type':'string','topic':'/A\\u007fB','label':'L'," LAYOUTS,
                    PAGE_DEF_ERR_BAD_TOPIC, "widgets[0].topic");
  expect_widget_err(
      "'type':'string','topic':'/A\x7f"
      "B','label':'L'," LAYOUTS,
      PAGE_DEF_ERR_BAD_TOPIC, "widgets[0].topic");
  // Slashes, spaces, non-ASCII and the rest are fine.
  expect_widget_ok(
      "'type':'string','topic':'/SmartDashboard/My Value \xC3\xA9 #1','label':'L'," LAYOUTS);
}

// BEHAVIOR: PAGEDEF-004
static void test_command_and_selectable_base_path_lengths(void) {
  static const struct {
    const char *kind;
    int max;
  } cases[] = {{"command_button", 55}, {"selectable", 48}, {"button_group", 48}};
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    char topic[80], m[700];
    memset(topic, 'a', sizeof(topic));
    topic[0] = '/';
    topic[cases[i].max] = '\0';
    snprintf(m, sizeof(m), "'type':'%s','topic':'%s','label':'L'," LAYOUTS, cases[i].kind, topic);
    expect_widget_ok(m);
    topic[cases[i].max] = 'a';
    topic[cases[i].max + 1] = '\0';
    snprintf(m, sizeof(m), "'type':'%s','topic':'%s','label':'L'," LAYOUTS, cases[i].kind, topic);
    expect_widget_err(m, PAGE_DEF_ERR_BAD_TOPIC, "widgets[0].topic");
  }
  // Another kind may use all 63.
  char topic[80], m[700];
  memset(topic, 'a', 63);
  topic[0] = '/';
  topic[63] = '\0';
  snprintf(m, sizeof(m), "'type':'toggle_switch','topic':'%s','label':'L'," LAYOUTS, topic);
  expect_widget_ok(m);
}

// BEHAVIOR: PAGEDEF-004
static void test_min_and_max(void) {
  const char *base = "'type':'number_bar','topic':'/A','label':'L','decimals':1,";
  char m[400];
  snprintf(m, sizeof(m), "%s'min':5,'max':5," LAYOUTS, base);
  expect_widget_err(m, PAGE_DEF_ERR_BAD_RANGE, "widgets[0].max");
  snprintf(m, sizeof(m), "%s'min':5,'max':-5," LAYOUTS, base);
  expect_widget_err(m, PAGE_DEF_ERR_BAD_RANGE, "widgets[0].max");
  snprintf(m, sizeof(m), "%s'min':0,'max':1e999," LAYOUTS, base);
  expect_widget_err(m, PAGE_DEF_ERR_BAD_RANGE, "widgets[0].max");
  snprintf(m, sizeof(m), "%s'min':-1e999,'max':1," LAYOUTS, base);
  expect_widget_err(m, PAGE_DEF_ERR_BAD_RANGE, "widgets[0].min");
  snprintf(m, sizeof(m), "%s'max':1,'min':1e999," LAYOUTS, base);
  expect_widget_err(m, PAGE_DEF_ERR_BAD_RANGE, "widgets[0].min");
  snprintf(m, sizeof(m), "%s'min':-1.5,'max':-1.25," LAYOUTS, base);
  expect_widget_ok(m);
  TEST_ASSERT_TRUE(g_page.widgets[0].has_range);
  // Order of the members does not matter.
  snprintf(m, sizeof(m), "%s'max':3,'min':2," LAYOUTS, base);
  expect_widget_ok(m);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 2.0, g_page.widgets[0].min);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 3.0, g_page.widgets[0].max);
  // Integers and non-integers are both accepted.
  snprintf(m, sizeof(m), "%s'min':-90,'max':90.5," LAYOUTS, base);
  expect_widget_ok(m);
}

// --- PAGEDEF-005: layouts ----------------------------------------------------------------

// BEHAVIOR: PAGEDEF-005, PAGEDEF-004
static void test_grid_and_cell_element_ranges(void) {
  expect("{'landscape':{'grid':[0,4]}}", PAGE_DEF_ERR_OUT_OF_RANGE, "landscape.grid[0]");
  expect("{'landscape':{'grid':[8,9]}}", PAGE_DEF_ERR_OUT_OF_RANGE, "landscape.grid[1]");
  expect("{'portrait':{'grid':[9,1]}}", PAGE_DEF_ERR_OUT_OF_RANGE, "portrait.grid[0]");
  TEST_ASSERT_NOT_NULL(strstr(g_err.detail, "9 is out of range 1..8"));
  expect("{'landscape':{'grid':[1]}}", PAGE_DEF_ERR_BAD_LENGTH, "landscape.grid");
  expect("{'landscape':{'grid':[]}}", PAGE_DEF_ERR_BAD_LENGTH, "landscape.grid");
  expect("{'landscape':{'grid':[1,2,3]}}", PAGE_DEF_ERR_BAD_LENGTH, "landscape.grid");
  expect("{'landscape':{'grid':[1,2,'x']}}", PAGE_DEF_ERR_BAD_LENGTH, "landscape.grid");
  expect("{'landscape':{'grid':[1.5,2]}}", PAGE_DEF_ERR_NOT_INTEGER, "landscape.grid[0]");
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':[8,0],'size':[1,1]}", PAGE_DEF_ERR_OUT_OF_RANGE,
                    "widgets[0].landscape.at[0]");
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':[0,-1],'size':[1,1]}",
                    PAGE_DEF_ERR_OUT_OF_RANGE, "widgets[0].landscape.at[1]");
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':[0,0],'size':[0,1]}", PAGE_DEF_ERR_OUT_OF_RANGE,
                    "widgets[0].landscape.size[0]");
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':[0,0],'size':[1,9]}", PAGE_DEF_ERR_OUT_OF_RANGE,
                    "widgets[0].landscape.size[1]");
  expect_widget_err(NUM_MEMBERS "," LAND ",'portrait':{'at':[0,0],'size':[9,1]}",
                    PAGE_DEF_ERR_OUT_OF_RANGE, "widgets[0].portrait.size[0]");
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':[0],'size':[1,1]}", PAGE_DEF_ERR_BAD_LENGTH,
                    "widgets[0].landscape.at");
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':[0,0],'size':[1,1,1]}", PAGE_DEF_ERR_BAD_LENGTH,
                    "widgets[0].landscape.size");
  expect_widget_err(NUM_MEMBERS ",'landscape':{'size':[1,1]}", PAGE_DEF_ERR_MISSING,
                    "widgets[0].landscape.at");
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':[0,0]}", PAGE_DEF_ERR_MISSING,
                    "widgets[0].landscape.size");
  expect_widget_err(NUM_MEMBERS ",'landscape':{}", PAGE_DEF_ERR_MISSING, "widgets[0].landscape.at");
  expect_widget_err(NUM_MEMBERS "," PORT, PAGE_DEF_ERR_MISSING, "widgets[0].landscape");
}

// BEHAVIOR: PAGEDEF-005
static void test_portrait_same_copies_the_landscape_layout(void) {
  expect_ok(
      "{'version':1,'order':3,'landscape':{'grid':[6,3]},'portrait':'same','widgets':["
      "{'type':'can_status','label':'A','landscape':{'at':[1,2],'size':[3,1]}},"
      "{'type':'can_status','label':'B','landscape':{'at':[4,0],'size':[2,3]}}]}");
  TEST_ASSERT_TRUE(g_page.portrait_same);
  TEST_ASSERT_EQUAL_UINT8(6, g_page.portrait_grid_cols);
  TEST_ASSERT_EQUAL_UINT8(3, g_page.portrait_grid_rows);
  for (int i = 0; i < 2; ++i) {
    TEST_ASSERT_EQUAL_MEMORY(&g_page.widgets[i].landscape, &g_page.widgets[i].portrait,
                             sizeof(page_def_cell_t));
  }
  TEST_ASSERT_EQUAL_UINT8(4, g_page.widgets[1].portrait.col);
  TEST_ASSERT_EQUAL_UINT8(3, g_page.widgets[1].portrait.row_span);
}

// BEHAVIOR: PAGEDEF-005
static void test_portrait_same_is_a_string_equal_to_same(void) {
  expect("{'portrait':'Same'}", PAGE_DEF_ERR_BAD_VALUE, "portrait");
  expect("{'portrait':'other'}", PAGE_DEF_ERR_BAD_VALUE, "portrait");
  expect("{'portrait':''}", PAGE_DEF_ERR_BAD_VALUE, "portrait");
  expect("{'portrait':'same '}", PAGE_DEF_ERR_BAD_VALUE, "portrait");
  expect("{'portrait':'sameaaaaaaaaaaaaaaaaaaaa'}", PAGE_DEF_ERR_BAD_VALUE, "portrait");
  expect("{'portrait':'s\\u0061me'}", PAGE_DEF_ERR_MISSING, "version");  // an escaped "same"
}

// BEHAVIOR: PAGEDEF-005, PAGE-053
static void test_portrait_blocks_follow_the_page_mode(void) {
  // Page has its own portrait grid: every widget needs a block.
  expect(PAGE_OPEN "{" NUM_MEMBERS "," LAND "}" PAGE_CLOSE, PAGE_DEF_ERR_MISSING,
         "widgets[0].portrait");
  expect(PAGE_OPEN "{" NUM_MEMBERS "," LAYOUTS "},{" NUM_MEMBERS
                   ",'landscape':{'at':[2,0],"
                   "'size':[1,1]}}" PAGE_CLOSE,
         PAGE_DEF_ERR_MISSING, "widgets[1].portrait");
  // "same": no widget may have one (even though its shape is fine).
  expect(
      "{'version':1,'order':0,'landscape':{'grid':[4,4]},'portrait':'same','widgets':["
      "{'type':'can_status','label':'A',"
      "'landscape':{'at':[0,0],'size':[1,1]},'portrait':{'at':[0,0],'size':[1,1]}}]}",
      PAGE_DEF_ERR_FORBIDDEN, "widgets[0].portrait");
  TEST_ASSERT_NOT_NULL(strstr(g_err.detail, "same"));
  // The "same" may come after the widgets in the text.
  expect(
      "{'widgets':[{'type':'can_status','label':'A',"
      "'landscape':{'at':[0,0],'size':[1,1]},'portrait':{'at':[0,0],'size':[1,1]}}],"
      "'version':1,'order':0,'landscape':{'grid':[4,4]},'portrait':'same'}",
      PAGE_DEF_ERR_FORBIDDEN, "widgets[0].portrait");
}

// BEHAVIOR: PAGEDEF-005
static void test_widget_counts(void) {
  expect("{'version':1,'order':1,'landscape':{'grid':[1,1]},'portrait':'same','widgets':[]}",
         PAGE_DEF_ERR_BAD_LENGTH, "widgets");
  // Nine is fine (two columns, so the grid's 8 rows suffice), ten is not (reported when the tenth
  // starts).
  char doc[3600];
  size_t n = (size_t)snprintf(doc, sizeof(doc),
                              "{'version':1,'order':1,'landscape':{'grid':[2,8]},'portrait':'same',"
                              "'widgets':[");
  for (int i = 0; i < 10; ++i) {
    n += (size_t)snprintf(
        doc + n, sizeof(doc) - n,
        "%s{'type':'can_status','label':'W','landscape':{'at':[%d,%d],'size':[1,1]}}", i ? "," : "",
        i < 9 ? i % 2 : 0, i < 9 ? i / 2 : 0);
    if (i == 8) {
      snprintf(doc + n, sizeof(doc) - n, "]}");
      expect_ok(doc);
      TEST_ASSERT_EQUAL_UINT8(9, g_page.widget_count);
    }
  }
  snprintf(doc + n, sizeof(doc) - n, "]}");
  expect(doc, PAGE_DEF_ERR_BAD_LENGTH, "widgets");
  TEST_ASSERT_NOT_NULL(strstr(g_err.detail, "at most 9"));
  // The tenth is reported as soon as it starts, even if it is not an object.
  const char *w = "{'type':'can_status','label':'W','landscape':{'at':[0,0],'size':[1,1]}}";
  n = (size_t)snprintf(doc, sizeof(doc), "{'widgets':[");
  for (int i = 0; i < 9; ++i) {
    n += (size_t)snprintf(doc + n, sizeof(doc) - n, "%s%s", i ? "," : "", w);
  }
  snprintf(doc + n, sizeof(doc) - n, ",5]}");
  expect(doc, PAGE_DEF_ERR_BAD_LENGTH, "widgets");
}

// BEHAVIOR: PAGEDEF-005, PAGE-035
static void test_button_group_is_at_most_4_rows(void) {
  const char *m = "'type':'button_group','topic':'/A','label':'L',";
  char doc[500];
  snprintf(doc, sizeof(doc),
           "%s'landscape':{'at':[0,0],'size':[8,4]},'portrait':{'at':[0,0],"
           "'size':[4,4]}",
           m);
  expect_widget_ok(doc);
  snprintf(doc, sizeof(doc),
           "%s'landscape':{'at':[0,0],'size':[8,5]},'portrait':{'at':[0,0],"
           "'size':[4,4]}",
           m);
  expect_widget_err(doc, PAGE_DEF_ERR_BAD_SPAN, "widgets[0].landscape.size");
  snprintf(doc, sizeof(doc),
           "%s'landscape':{'at':[0,0],'size':[8,4]},'portrait':{'at':[0,0],"
           "'size':[1,5]}",
           m);
  expect_widget_err(doc, PAGE_DEF_ERR_BAD_SPAN, "widgets[0].portrait.size");
  // Other kinds may be 8 rows tall.
  expect_widget_ok(
      "'type':'string','topic':'/A','label':'L','landscape':{'at':[0,0],'size':[1,4]},"
      "'portrait':{'at':[0,0],'size':[1,8]}");
}

// BEHAVIOR: PAGEDEF-005
static void test_cells_must_lie_inside_the_grid(void) {
  // Landscape grid is 8x4, portrait grid 4x8 in PAGE_OPEN.
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':[6,0],'size':[3,1]}," PORT,
                    PAGE_DEF_ERR_OFF_GRID, "widgets[0].landscape");
  TEST_ASSERT_NOT_NULL(strstr(g_err.detail, "8-column"));
  expect_widget_err(NUM_MEMBERS ",'landscape':{'at':[0,3],'size':[1,2]}," PORT,
                    PAGE_DEF_ERR_OFF_GRID, "widgets[0].landscape");
  TEST_ASSERT_NOT_NULL(strstr(g_err.detail, "4-row"));
  expect_widget_err(NUM_MEMBERS "," LAND ",'portrait':{'at':[3,0],'size':[2,1]}",
                    PAGE_DEF_ERR_OFF_GRID, "widgets[0].portrait");
  expect_widget_err(NUM_MEMBERS "," LAND ",'portrait':{'at':[0,7],'size':[1,2]}",
                    PAGE_DEF_ERR_OFF_GRID, "widgets[0].portrait");
  // Exactly filling the grid is fine, in both layouts.
  expect_widget_ok(NUM_MEMBERS
                   ",'landscape':{'at':[0,0],'size':[8,4]},"
                   "'portrait':{'at':[0,0],'size':[4,8]}");
  // All landscape cells are checked before any portrait cell.
  expect(PAGE_OPEN "{" NUM_MEMBERS "," LAND ",'portrait':{'at':[3,0],'size':[2,1]}},{" NUM_MEMBERS
                   ",'landscape':{'at':[7,0],'size':[2,1]}," PORT "}" PAGE_CLOSE,
         PAGE_DEF_ERR_OFF_GRID, "widgets[1].landscape");
}

// BEHAVIOR: PAGEDEF-005
static void test_overlapping_widgets(void) {
  expect(PAGE_OPEN "{" NUM_MEMBERS "," LAYOUTS "},{" NUM_MEMBERS "," LAND "," PORT "}" PAGE_CLOSE,
         PAGE_DEF_ERR_OVERLAP, "widgets[1].landscape");
  TEST_ASSERT_NOT_NULL(strstr(g_err.detail, "overlaps widgets[0]"));
  // Landscape cells are clear of each other; portrait ones are not.
  expect(PAGE_OPEN
         "{" NUM_MEMBERS
         ",'landscape':{'at':[0,0],'size':[2,1]},"
         "'portrait':{'at':[0,0],'size':[2,2]}},{" NUM_MEMBERS
         ",'landscape':{'at':[2,0],'size':[2,1]},'portrait':{'at':[1,1],'size':[1,1]}}" PAGE_CLOSE,
         PAGE_DEF_ERR_OVERLAP, "widgets[1].portrait");
  // Touching edges do not overlap; corner overlap does.
  expect_ok(
      PAGE_OPEN
      "{" NUM_MEMBERS
      ",'landscape':{'at':[0,0],'size':[2,2]},"
      "'portrait':{'at':[0,0],'size':[2,2]}},{" NUM_MEMBERS
      ",'landscape':{'at':[2,0],'size':[2,2]},'portrait':{'at':[0,2],'size':[2,2]}}" PAGE_CLOSE);
  // Pairs are tried (i<j, i ascending) in order: widget 2 hits widget 0 first.
  expect(
      "{'version':1,'order':0,'landscape':{'grid':[4,1]},'portrait':'same','widgets':["
      "{'type':'can_status','label':'A','landscape':{'at':[0,0],'size':[2,1]}},"
      "{'type':'can_status','label':'B','landscape':{'at':[2,0],'size':[1,1]}},"
      "{'type':'can_status','label':'C','landscape':{'at':[1,0],'size':[2,1]}}]}",
      PAGE_DEF_ERR_OVERLAP, "widgets[2].landscape");
  TEST_ASSERT_NOT_NULL(strstr(g_err.detail, "widgets[0]"));
}

// --- order of checks ---------------------------------------------------------------------

// BEHAVIOR: PAGEDEF-002, PAGEDEF-003
static void test_end_of_widget_checks_run_in_the_specified_order(void) {
  // type, then topic/label/..., then landscape.
  expect_widget_err("'label':'L'", PAGE_DEF_ERR_MISSING, "widgets[0].type");
  expect_widget_err("'type':'numeric'", PAGE_DEF_ERR_MISSING, "widgets[0].topic");
  expect_widget_err("'type':'numeric','topic':'/A'", PAGE_DEF_ERR_MISSING, "widgets[0].label");
  expect_widget_err("'type':'numeric','topic':'/A','label':'L'", PAGE_DEF_ERR_MISSING,
                    "widgets[0].decimals");
  expect_widget_err("'type':'numeric','topic':'/A','label':'L','decimals':1", PAGE_DEF_ERR_MISSING,
                    "widgets[0].landscape");
  // forbidden fields come in member order too (topic before invert).
  expect_widget_err("'type':'can_status','label':'L','invert':true,'topic':'/A'",
                    PAGE_DEF_ERR_FORBIDDEN, "widgets[0].topic");
  // landscape missing comes before the base-path length, which comes before bad_range.
  char topic[80];
  memset(topic, 'a', 60);
  topic[0] = '/';
  topic[60] = '\0';
  char m[400];
  snprintf(m, sizeof(m), "'type':'command_button','topic':'%s','label':'L'", topic);
  expect_widget_err(m, PAGE_DEF_ERR_MISSING, "widgets[0].landscape");
  snprintf(m, sizeof(m), "'type':'command_button','topic':'%s','label':'L'," LAYOUTS, topic);
  expect_widget_err(m, PAGE_DEF_ERR_BAD_TOPIC, "widgets[0].topic");
  // The pass's own errors (here: a bad string after the members that would be missing)
  // come before any end-of-widget check.
  expect_widget_err("'type':'numeric','label':'a\\u0000'", PAGE_DEF_ERR_BAD_STRING,
                    "widgets[0].label");
  // A widget's end-of-widget error comes before a later widget's pass error.
  expect(PAGE_OPEN "{'type':'numeric'},{'type':5}" PAGE_CLOSE, PAGE_DEF_ERR_MISSING,
         "widgets[0].topic");
}

// BEHAVIOR: PAGEDEF-002, PAGEDEF-005
static void test_whole_document_checks_run_after_the_pass(void) {
  // A page member that is absent is reported only after the whole text was read,
  // so an error later in the text wins.
  expect(
      "{'version':1,'order':1,'landscape':{'grid':[1,1]},'portrait':'same','widgets':[],"
      "'bogus':1}",
      PAGE_DEF_ERR_UNKNOWN_KEY, "bogus");
  expect("{'order':1} x", PAGE_DEF_ERR_SYNTAX, "");
  // Missing members in the order version, order, landscape, portrait, widgets.
  expect("{'widgets':[]}", PAGE_DEF_ERR_MISSING, "version");
  // Missing members before an empty widgets array; off-grid before overlap.
  expect(
      "{'version':1,'order':1,'landscape':{'grid':[1,1]},'portrait':'same','widgets':["
      "{'type':'can_status','label':'A','landscape':{'at':[0,0],'size':[1,1]}},"
      "{'type':'can_status','label':'B','landscape':{'at':[0,0],'size':[2,1]}}]}",
      PAGE_DEF_ERR_OFF_GRID, "widgets[1].landscape");
}

// --- PAGEDEF-006: equivalent documents -------------------------------------------------------

static page_def_t parse_to(const char *json) {
  page_def_t p;
  page_def_error_t e;
  memset(&p, 0xA5, sizeof(p));  // garbage that the parser must wipe
  TEST_ASSERT_TRUE_MESSAGE(page_def_parse(json, strlen(json), &p, &e), json);
  return p;
}

// BEHAVIOR: PAGEDEF-006
static void test_equivalent_documents_parse_memcmp_equal(void) {
  const char *minified =
      q("{'version':1,'order':7,'hidden':true,'landscape':{'grid':[8,4]},"
        "'portrait':{'grid':[4,8]},'widgets':[{'type':'number_bar','topic':'/Bar','label':'Bar',"
        "'decimals':2,'unit':'V','min':-12.5,'max':1000,"
        "'landscape':{'at':[0,1],'size':[8,1]},'portrait':{'at':[0,2],'size':[4,2]}},"
        "{'type':'boolean','topic':'/B','label':'\xC3\xA9','invert':true,"
        "'landscape':{'at':[0,0],'size':[1,1]},'portrait':{'at':[0,0],'size':[1,1]}}]}");
  // The same page pretty-printed, with tabs/CRLF, escapes, and a BOM.
  const char *pretty =
      q("\xEF\xBB\xBF{\r\n  'version' : 1 ,\r\n\t'order': 7,\n  'hidden': true,\n"
        "  'landscape': { 'grid': [ 8 , 4 ] },\n  'portrait': { 'grid': [4, 8] },\n"
        "  'widgets': [\n    {\n      'type': 'number_bar',\n      'topic': '\\/Bar',\n"
        "      'label': 'Bar',\n      'decimals': 2,\n      'unit': 'V',\n"
        "      'min': -1.25e1,\n      'max': 1E3,\n"
        "      'landscape': { 'at': [0, 1], 'size': [8, 1] },\n"
        "      'portrait': { 'at': [0, 2], 'size': [4, 2] }\n    },\n    {\n"
        "      'type': 'boolean',\n      'topic': '/B',\n      'label': '\\u00e9',\n"
        "      'invert': true,\n      'landscape': { 'at': [0, 0], 'size': [1, 1] },\n"
        "      'portrait': { 'at': [0, 0], 'size': [1, 1] }\n    }\n  ]\n}\n");
  // Keys in another order, everywhere (widgets reversed members, root shuffled).
  const char *reordered =
      q("{'widgets':[{'portrait':{'size':[4,2],'at':[0,2]},'landscape':{'size':[8,1],'at':[0,1]},"
        "'max':1000,'min':-12.5,'unit':'V','decimals':2,'label':'Bar','topic':'/Bar',"
        "'type':'number_bar'},{'invert':true,'label':'\xC3\xA9','topic':'/B',"
        "'portrait':{'at':[0,0],'size':[1,1]},'landscape':{'at':[0,0],'size':[1,1]},"
        "'type':'boolean'}],'hidden':true,'portrait':{'grid':[4,8]},'order':7,"
        "'landscape':{'grid':[8,4]},'version':1}");
  page_def_t a = parse_to(minified);
  page_def_t b = parse_to(pretty);
  page_def_t c = parse_to(reordered);
  TEST_ASSERT_EQUAL_MEMORY(&a, &b, sizeof(a));
  TEST_ASSERT_EQUAL_MEMORY(&a, &c, sizeof(a));
  // "same" in different spellings.
  page_def_t d =
      parse_to(q("{'version':1,'order':0,'landscape':{'grid':[2,2]},'portrait':'same',"
                 "'widgets':[{'type':'can_status','label':'A','landscape':{'at':[0,0],"
                 "'size':[1,1]}}]}"));
  page_def_t e =
      parse_to(q("{ 'widgets' : [ { 'label':'A' , 'landscape':{'size':[1,1],'at':[0,0]},"
                 "'type':'can_status' } ], 'portrait':'s\\u0061me', 'landscape':"
                 "{'grid':[2,2]}, 'order':0, 'version':1 }"));
  TEST_ASSERT_EQUAL_MEMORY(&d, &e, sizeof(d));
  // The zeroing is complete: slots past widget_count are zero.
  TEST_ASSERT_EQUAL_UINT8(1, d.widget_count);
  const page_def_widget_t zero = {0};
  TEST_ASSERT_EQUAL_MEMORY(&zero, &d.widgets[1], sizeof(zero));
}

// BEHAVIOR: PAGEDEF-006
static void test_parse_zeroes_out_before_it_starts(void) {
  memset(&g_page, 0xFF, sizeof(g_page));
  memset(&g_err, 0xFF, sizeof(g_err));
  TEST_ASSERT_FALSE(page_def_parse("{", 1, &g_page, &g_err));
  TEST_ASSERT_EQUAL_UINT8(0, g_page.widget_count);
  TEST_ASSERT_EQUAL_INT(0, g_page.order);
  memset(&g_err, 0xFF, sizeof(g_err));
  TEST_ASSERT_TRUE(parse_q(PAGE_OPEN "{" NUM_MEMBERS "," LAYOUTS "}" PAGE_CLOSE));
  TEST_ASSERT_EQUAL_INT(PAGE_DEF_OK, g_err.code);
  TEST_ASSERT_EQUAL_STRING("", g_err.path);
  TEST_ASSERT_EQUAL_STRING("", g_err.detail);
  // A NULL err is allowed.
  TEST_ASSERT_TRUE(page_def_parse(q(PAGE_OPEN "{" NUM_MEMBERS "," LAYOUTS "}" PAGE_CLOSE),
                                  strlen(PAGE_OPEN "{" NUM_MEMBERS "," LAYOUTS "}" PAGE_CLOSE),
                                  &g_page, NULL));
}

// --- PAGEDEF-008: page key ---------------------------------------------------------------

static bool key_ok(const char *key) {
  return page_def_check_key(key, strlen(key), &g_err);
}

// BEHAVIOR: PAGEDEF-008, CAM-DISC-005
static void test_page_keys(void) {
  TEST_ASSERT_TRUE(key_ok("Shooter"));
  TEST_ASSERT_EQUAL_INT(PAGE_DEF_OK, g_err.code);
  TEST_ASSERT_TRUE(key_ok("a"));
  TEST_ASSERT_TRUE(key_ok("My Page: 2 (left) #1"));
  TEST_ASSERT_TRUE(key_ok("Cam"));  // only the exact prefix "Cam:" is reserved
  TEST_ASSERT_TRUE(key_ok("cam:Front"));
  TEST_ASSERT_TRUE(key_ok("XCam:Front"));
  TEST_ASSERT_TRUE(key_ok("\xC3\xA9\xF0\x9F\x98\x80"));
  // 31 bytes ok, 32 not; length counts bytes.
  char key[40];
  repeat_text(key, "a", 31);
  TEST_ASSERT_TRUE(key_ok(key));
  repeat_text(key, "a", 32);
  TEST_ASSERT_FALSE(key_ok(key));
  check_err("32", PAGE_DEF_ERR_BAD_KEY, "");
  TEST_ASSERT_FALSE(key_ok(""));
  check_err("empty", PAGE_DEF_ERR_BAD_KEY, "");
  TEST_ASSERT_FALSE(key_ok("a/b"));
  check_err("slash", PAGE_DEF_ERR_BAD_KEY, "");
  TEST_ASSERT_FALSE(key_ok("a\"b"));
  check_err("quote", PAGE_DEF_ERR_BAD_KEY, "");
  TEST_ASSERT_FALSE(key_ok("a\\b"));
  check_err("backslash", PAGE_DEF_ERR_BAD_KEY, "");
  TEST_ASSERT_FALSE(key_ok("a\tb"));
  check_err("tab", PAGE_DEF_ERR_BAD_KEY, "");
  TEST_ASSERT_FALSE(key_ok("a\x7f"));
  check_err("DEL", PAGE_DEF_ERR_BAD_KEY, "");
  TEST_ASSERT_FALSE(key_ok("a\xC0\x80"));
  check_err("overlong", PAGE_DEF_ERR_BAD_KEY, "");
  TEST_ASSERT_FALSE(key_ok("a\xC3"));
  check_err("truncated", PAGE_DEF_ERR_BAD_KEY, "");
  TEST_ASSERT_FALSE(key_ok("\xED\xA0\x80"));
  check_err("surrogate", PAGE_DEF_ERR_BAD_KEY, "");
  TEST_ASSERT_FALSE(key_ok("Cam:Front"));
  check_err("camera prefix", PAGE_DEF_ERR_BAD_KEY, "");
  TEST_ASSERT_FALSE(key_ok("Cam:"));
  check_err("camera prefix alone", PAGE_DEF_ERR_BAD_KEY, "");
  // An embedded NUL is a control character, and a NULL err is allowed.
  TEST_ASSERT_FALSE(page_def_check_key("a\0b", 3, &g_err));
  TEST_ASSERT_FALSE(page_def_check_key("a/b", 3, NULL));
  TEST_ASSERT_TRUE(page_def_check_key("ab", 2, NULL));
}

// --- names and formatting ----------------------------------------------------------------

// page_def_kind_member_use() is the table tools read (the web page builder); it must say exactly what the
// parser enforces: a required member's absence is "missing", a forbidden member's presence is "forbidden",
// and a document made of the required members alone, plus any one optional member, is valid.
static void test_kind_member_use_matches_the_parser(void) {
  static const struct {
    const char *name;
    const char *json;
  } members[] = {
      {"topic", "'topic':'/A'"},   {"label", "'label':'L'"},     {"min", "'min':0"},
      {"max", "'max':1"},          {"decimals", "'decimals':1"}, {"unit", "'unit':'u'"},
      {"invert", "'invert':true"},
  };
  const size_t count = sizeof(members) / sizeof(members[0]);
  for (int k = 0; k < PAGE_DEF_KIND_COUNT; ++k) {
    const char *kind = page_def_kind_name((page_def_kind_t)k);
    char base[512];
    int n = snprintf(base, sizeof(base), "'type':'%s'", kind);
    for (size_t m = 0; m < count; ++m) {
      if (page_def_kind_member_use((page_def_kind_t)k, members[m].name) == 2) {
        n += snprintf(base + n, sizeof(base) - (size_t)n, ",%s", members[m].json);
      }
    }
    char doc[1024];
    snprintf(doc, sizeof(doc), "%s,%s", base, LAND);
    char msg[96];
    snprintf(msg, sizeof(msg), "kind %s, required members only", kind);
    // The page has its own portrait grid (PAGE_OPEN), so each widget needs a portrait cell too.
    char full[1200];
    snprintf(full, sizeof(full), "%s,%s", doc, PORT);
    TEST_ASSERT_TRUE_MESSAGE(parse_q(one_widget_doc(full)), msg);
    for (size_t m = 0; m < count; ++m) {
      const int use = page_def_kind_member_use((page_def_kind_t)k, members[m].name);
      snprintf(msg, sizeof(msg), "kind %s, member %s (use %d)", kind, members[m].name, use);
      char with[1400];
      if (use == 2) {
        // Drop it: it must be reported missing.
        char without[512];
        int w = snprintf(without, sizeof(without), "'type':'%s'", kind);
        for (size_t o = 0; o < count; ++o) {
          if (o != m && page_def_kind_member_use((page_def_kind_t)k, members[o].name) == 2) {
            w += snprintf(without + w, sizeof(without) - (size_t)w, ",%s", members[o].json);
          }
        }
        snprintf(with, sizeof(with), "%s,%s,%s", without, LAND, PORT);
        TEST_ASSERT_FALSE_MESSAGE(parse_q(one_widget_doc(with)), msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(PAGE_DEF_ERR_MISSING, g_err.code, msg);
      } else {
        snprintf(with, sizeof(with), "%s,%s,%s,%s", base, members[m].json, LAND, PORT);
        const bool ok = parse_q(one_widget_doc(with));
        TEST_ASSERT_EQUAL_INT_MESSAGE(use == 1, ok, msg);
        if (!ok) {
          TEST_ASSERT_EQUAL_INT_MESSAGE(PAGE_DEF_ERR_FORBIDDEN, g_err.code, msg);
        }
      }
    }
  }
  TEST_ASSERT_EQUAL_INT(0, page_def_kind_member_use(PAGE_DEF_KIND_COUNT, "topic"));
  TEST_ASSERT_EQUAL_INT(0, page_def_kind_member_use(PAGE_DEF_KIND_NUMERIC, "landscape"));
  TEST_ASSERT_EQUAL_INT(0, page_def_kind_member_use(PAGE_DEF_KIND_NUMERIC, NULL));
}

static void test_code_and_kind_names(void) {
  TEST_ASSERT_EQUAL_STRING("ok", page_def_error_code_name(PAGE_DEF_OK));
  TEST_ASSERT_EQUAL_STRING("too_large", page_def_error_code_name(PAGE_DEF_ERR_TOO_LARGE));
  TEST_ASSERT_EQUAL_STRING("syntax", page_def_error_code_name(PAGE_DEF_ERR_SYNTAX));
  TEST_ASSERT_EQUAL_STRING("bad_string", page_def_error_code_name(PAGE_DEF_ERR_BAD_STRING));
  TEST_ASSERT_EQUAL_STRING("wrong_type", page_def_error_code_name(PAGE_DEF_ERR_WRONG_TYPE));
  TEST_ASSERT_EQUAL_STRING("unknown_key", page_def_error_code_name(PAGE_DEF_ERR_UNKNOWN_KEY));
  TEST_ASSERT_EQUAL_STRING("duplicate_key", page_def_error_code_name(PAGE_DEF_ERR_DUPLICATE_KEY));
  TEST_ASSERT_EQUAL_STRING("missing", page_def_error_code_name(PAGE_DEF_ERR_MISSING));
  TEST_ASSERT_EQUAL_STRING("forbidden", page_def_error_code_name(PAGE_DEF_ERR_FORBIDDEN));
  TEST_ASSERT_EQUAL_STRING("not_integer", page_def_error_code_name(PAGE_DEF_ERR_NOT_INTEGER));
  TEST_ASSERT_EQUAL_STRING("out_of_range", page_def_error_code_name(PAGE_DEF_ERR_OUT_OF_RANGE));
  TEST_ASSERT_EQUAL_STRING("bad_length", page_def_error_code_name(PAGE_DEF_ERR_BAD_LENGTH));
  TEST_ASSERT_EQUAL_STRING("bad_value", page_def_error_code_name(PAGE_DEF_ERR_BAD_VALUE));
  TEST_ASSERT_EQUAL_STRING("unsupported_version",
                           page_def_error_code_name(PAGE_DEF_ERR_UNSUPPORTED_VERSION));
  TEST_ASSERT_EQUAL_STRING("unknown_kind", page_def_error_code_name(PAGE_DEF_ERR_UNKNOWN_KIND));
  TEST_ASSERT_EQUAL_STRING("builtin_only", page_def_error_code_name(PAGE_DEF_ERR_BUILTIN_ONLY));
  TEST_ASSERT_EQUAL_STRING("bad_topic", page_def_error_code_name(PAGE_DEF_ERR_BAD_TOPIC));
  TEST_ASSERT_EQUAL_STRING("bad_span", page_def_error_code_name(PAGE_DEF_ERR_BAD_SPAN));
  TEST_ASSERT_EQUAL_STRING("off_grid", page_def_error_code_name(PAGE_DEF_ERR_OFF_GRID));
  TEST_ASSERT_EQUAL_STRING("overlap", page_def_error_code_name(PAGE_DEF_ERR_OVERLAP));
  TEST_ASSERT_EQUAL_STRING("bad_range", page_def_error_code_name(PAGE_DEF_ERR_BAD_RANGE));
  TEST_ASSERT_EQUAL_STRING("bad_key", page_def_error_code_name(PAGE_DEF_ERR_BAD_KEY));
  TEST_ASSERT_NULL(page_def_error_code_name(PAGE_DEF_ERR_COUNT));
  TEST_ASSERT_NULL(page_def_error_code_name((page_def_error_code_t)-1));
  for (int c = 0; c < PAGE_DEF_ERR_COUNT; ++c) {
    TEST_ASSERT_NOT_NULL(page_def_error_code_name((page_def_error_code_t)c));
  }
  TEST_ASSERT_EQUAL_STRING("boolean", page_def_kind_name(PAGE_DEF_KIND_BOOLEAN));
  TEST_ASSERT_EQUAL_STRING("can_status", page_def_kind_name(PAGE_DEF_KIND_CAN_STATUS));
  TEST_ASSERT_EQUAL_STRING("canivore", page_def_kind_name(PAGE_DEF_KIND_CANIVORE));
}

static void test_error_format(void) {
  page_def_error_t e;
  char out[128];
  memset(&e, 0, sizeof(e));
  e.code = PAGE_DEF_ERR_SYNTAX;
  strcpy(e.detail, "at byte 3: expected ':'");
  TEST_ASSERT_EQUAL_size_t(strlen("(root): at byte 3: expected ':'"),
                           page_def_error_format(&e, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("(root): at byte 3: expected ':'", out);
  strcpy(e.path, "widgets[2].landscape.size[0]");
  strcpy(e.detail, "9 is out of range 1..8");
  page_def_error_format(&e, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("widgets[2].landscape.size[0]: 9 is out of range 1..8", out);
  // Truncation is NUL-terminated and never overflows, at every size.
  size_t full = strlen(out);
  for (size_t size = 0; size <= full + 3; ++size) {
    char buf[96];
    memset(buf, 'X', sizeof(buf));
    size_t n = page_def_error_format(&e, buf, size);
    if (size == 0) {
      TEST_ASSERT_EQUAL_size_t(0, n);
      TEST_ASSERT_EQUAL_CHAR('X', buf[0]);
      continue;
    }
    TEST_ASSERT_EQUAL_size_t(strlen(buf), n);
    TEST_ASSERT_TRUE(n < size);
    TEST_ASSERT_EQUAL_CHAR('X', buf[size]);
    TEST_ASSERT_EQUAL_INT(0, strncmp(buf, out, n));
  }
  // A real parse error formats the same way.
  TEST_ASSERT_FALSE(parse_q("{'order':1001}"));
  page_def_error_format(&g_err, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("order: 1001 is out of range -1000..1000", out);
  TEST_ASSERT_FALSE(parse_q("[]"));
  page_def_error_format(&g_err, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING_LEN("(root): ", out, 8);
}

// The detail texts of the spec's section 6.
static void test_error_detail_texts(void) {
  expect("{'landscape':{'grid':[9,1]}}", PAGE_DEF_ERR_OUT_OF_RANGE, "landscape.grid[0]");
  TEST_ASSERT_EQUAL_STRING("9 is out of range 1..8", g_err.detail);
  expect("{'version':2}", PAGE_DEF_ERR_UNSUPPORTED_VERSION, "version");
  TEST_ASSERT_EQUAL_STRING("version 2; this board reads version 1", g_err.detail);
  expect("{'x':1}", PAGE_DEF_ERR_UNKNOWN_KEY, "x");
  TEST_ASSERT_EQUAL_STRING("unknown key", g_err.detail);
  expect_widget_err("'type':'swerve_chassis'", PAGE_DEF_ERR_BUILTIN_ONLY, "widgets[0].type");
  TEST_ASSERT_EQUAL_STRING("\"swerve_chassis\" is only for built-in pages", g_err.detail);
  expect_widget_err("'type':'numeric','topic':'/A','label':'L','decimals':9," LAYOUTS,
                    PAGE_DEF_ERR_OUT_OF_RANGE, "widgets[0].decimals");
  TEST_ASSERT_EQUAL_STRING("9 is out of range 0..6", g_err.detail);
  expect("{'portrait':3}", PAGE_DEF_ERR_WRONG_TYPE, "portrait");
  TEST_ASSERT_EQUAL_STRING("expected an object or \"same\"", g_err.detail);
  expect(PAGE_OPEN "{" NUM_MEMBERS ",'landscape':{'at':[6,0],'size':[3,1]}," PORT "}" PAGE_CLOSE,
         PAGE_DEF_ERR_OFF_GRID, "widgets[0].landscape");
  TEST_ASSERT_EQUAL_STRING("columns 6..9 run past the 8-column grid", g_err.detail);
}

// --- the corpus --------------------------------------------------------------------------

static char *read_whole_file(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f) {
    return NULL;
  }
  size_t cap = 1024, n = 0;
  char *buf = (char *)malloc(cap);
  while (buf) {
    size_t got = fread(buf + n, 1, cap - n, f);
    n += got;
    if (n < cap) {
      break;
    }
    cap *= 2;
    char *grown = (char *)realloc(buf, cap);
    if (!grown) {
      free(buf);
      buf = NULL;
    } else {
      buf = grown;
    }
  }
  fclose(f);
  *len = n;
  return buf;
}

// Parses a corpus file from an exactly-sized heap block, so a read past the end is
// something a sanitizer sees. *readable is false when the file could not be read.
static bool parse_corpus_file(const char *path, bool *readable) {
  size_t len = 0;
  char *text = read_whole_file(path, &len);
  *readable = text != NULL;
  if (!text) {
    return false;
  }
  char *exact = (char *)malloc(len ? len : 1);
  memcpy(exact, text, len);
  free(text);
  bool ok = page_def_parse(exact, len, &g_page, &g_err);
  free(exact);
  return ok;
}

// Checks one invalid corpus file against its .expect; returns a reason, or NULL when it
// matches. The text lives in a static buffer.
static const char *check_invalid_file(const char *file) {
  static char why[1400];
  // <name>.json's expectation lives next to it, as <name>.expect.
  char expect_path[1024];
  size_t flen = strlen(file);
  if (flen <= 5 || flen >= sizeof(expect_path)) {
    return "bad file name";
  }
  memcpy(expect_path, file, flen - 5);
  strcpy(expect_path + flen - 5, ".expect");
  size_t elen = 0;
  char *expect_buf = read_whole_file(expect_path, &elen);
  if (!expect_buf) {
    snprintf(why, sizeof(why), "missing expectation file %s", expect_path);
    return why;
  }
  // First line: <code_name> <path> [schema-accepts]
  char line[256];
  size_t ln = 0;
  while (ln < elen && ln < sizeof(line) - 1 && expect_buf[ln] != '\n' && expect_buf[ln] != '\r') {
    line[ln] = expect_buf[ln];
    ++ln;
  }
  line[ln] = '\0';
  free(expect_buf);
  char code_name[40] = "", path[200] = "";
  if (sscanf(line, "%39s %199s", code_name, path) != 2) {
    snprintf(why, sizeof(why), "%s: malformed expectation '%s'", expect_path, line);
    return why;
  }
  bool readable;
  bool ok = parse_corpus_file(file, &readable);
  if (!readable) {
    snprintf(why, sizeof(why), "cannot read %s", file);
    return why;
  }
  if (ok) {
    snprintf(why, sizeof(why), "%s: accepted, expected '%s'", file, line);
    return why;
  }
  bool path_ok =
      strcmp(path, "*") == 0 || strcmp(strcmp(path, "(root)") == 0 ? "" : path, g_err.path) == 0;
  if (strcmp(code_name, page_def_error_code_name(g_err.code)) != 0 || !path_ok) {
    snprintf(why, sizeof(why), "%s: expected '%s', got %s at '%s' (%s)", file, line,
             page_def_error_code_name(g_err.code), g_err.path, g_err.detail);
    return why;
  }
  return NULL;
}

// Every corpus file is replayed and every mismatch printed before the test fails.
// BEHAVIOR: PAGEDEF-001, PAGEDEF-002, PAGEDEF-003, PAGEDEF-004, PAGEDEF-005
static void test_corpus_matches_expectations(void) {
  int failures = 0;
  for (size_t i = 0; kPageDefValidFiles[i]; ++i) {
    bool readable;
    bool ok = parse_corpus_file(kPageDefValidFiles[i], &readable);
    if (!readable || !ok) {
      printf("corpus: %s: %s (%s at '%s')\n", kPageDefValidFiles[i],
             readable ? "valid page rejected" : "unreadable", page_def_error_code_name(g_err.code),
             g_err.path);
      ++failures;
    }
  }
  for (size_t i = 0; kPageDefInvalidFiles[i]; ++i) {
    const char *why = check_invalid_file(kPageDefInvalidFiles[i]);
    if (why) {
      printf("corpus: %s\n", why);
      ++failures;
    }
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, failures, "corpus mismatches listed above");
}

// A page with its own portrait layout can hold the full PAGE_DEF_MAX_WIDGETS: the parser once tracked which
// widgets had a `portrait` block in 8 bits, so the ninth widget of such a page was always "required".
static void test_a_nine_widget_page_with_a_portrait_layout_parses(void) {
  char json[2048];
  size_t n = (size_t)snprintf(json, sizeof(json),
                              "{\"version\":1,\"order\":1,\"landscape\":{\"grid\":[8,4]},"
                              "\"portrait\":{\"grid\":[4,8]},\"widgets\":[");
  for (int i = 0; i < PAGE_DEF_MAX_WIDGETS; ++i) {
    n += (size_t)snprintf(json + n, sizeof(json) - n,
                          "%s{\"type\":\"usb_ok\",\"landscape\":{\"at\":[%d,%d],\"size\":[1,1]},"
                          "\"portrait\":{\"at\":[%d,%d],\"size\":[1,1]}}",
                          i == 0 ? "" : ",", i % 8, i / 8, i % 4, i / 4);
  }
  snprintf(json + n, sizeof(json) - n, "]}");
  char msg[160];
  snprintf(msg, sizeof(msg), "got %s at '%s' (%s)", page_def_error_code_name(g_err.code),
           g_err.path, g_err.detail);
  TEST_ASSERT_TRUE_MESSAGE(parse_text(json), msg);
  TEST_ASSERT_EQUAL_UINT8(PAGE_DEF_MAX_WIDGETS, g_page.widget_count);
  TEST_ASSERT_EQUAL_UINT8(1, g_page.widgets[PAGE_DEF_MAX_WIDGETS - 1].landscape.row);
  TEST_ASSERT_EQUAL_UINT8(2, g_page.widgets[PAGE_DEF_MAX_WIDGETS - 1].portrait.row);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_empty_and_blank_documents_are_syntax_errors);
  RUN_TEST(test_a_nine_widget_page_with_a_portrait_layout_parses);
  RUN_TEST(test_root_must_be_an_object);
  RUN_TEST(test_trailing_data_and_structure_errors_are_syntax);
  RUN_TEST(test_the_number_grammar_is_strict);
  RUN_TEST(test_string_escape_and_utf8_errors_are_bad_string);
  RUN_TEST(test_unterminated_string_is_syntax);
  RUN_TEST(test_valid_strings_are_decoded);
  RUN_TEST(test_a_leading_bom_is_skipped);
  RUN_TEST(test_exactly_8000_bytes_are_read_and_8001_are_too_large);
  RUN_TEST(test_parse_reads_only_len_bytes);
  RUN_TEST(test_parsed_field_values);
  RUN_TEST(test_doubles_are_parsed_without_strtod);
  RUN_TEST(test_ranges_and_saturation_of_integers);
  RUN_TEST(test_unknown_keys);
  RUN_TEST(test_duplicate_keys);
  RUN_TEST(test_wrong_types);
  RUN_TEST(test_required_page_members);
  RUN_TEST(test_hidden_is_optional_and_defaults_to_false);
  RUN_TEST(test_version_must_be_1);
  RUN_TEST(test_every_kind_parses_with_its_required_fields);
  RUN_TEST(test_a_missing_required_field_is_reported_at_its_own_path);
  RUN_TEST(test_a_field_the_kind_does_not_take_is_forbidden);
  RUN_TEST(test_a_preset_takes_no_topic_and_an_optional_label);
  RUN_TEST(test_unknown_and_builtin_only_kinds);
  RUN_TEST(test_widget_index_appears_in_the_path);
  RUN_TEST(test_decimals_range);
  RUN_TEST(test_string_lengths_are_utf8_bytes);
  RUN_TEST(test_topic_lengths);
  RUN_TEST(test_topic_characters);
  RUN_TEST(test_command_and_selectable_base_path_lengths);
  RUN_TEST(test_min_and_max);
  RUN_TEST(test_grid_and_cell_element_ranges);
  RUN_TEST(test_portrait_same_copies_the_landscape_layout);
  RUN_TEST(test_portrait_same_is_a_string_equal_to_same);
  RUN_TEST(test_portrait_blocks_follow_the_page_mode);
  RUN_TEST(test_widget_counts);
  RUN_TEST(test_button_group_is_at_most_4_rows);
  RUN_TEST(test_cells_must_lie_inside_the_grid);
  RUN_TEST(test_overlapping_widgets);
  RUN_TEST(test_end_of_widget_checks_run_in_the_specified_order);
  RUN_TEST(test_whole_document_checks_run_after_the_pass);
  RUN_TEST(test_equivalent_documents_parse_memcmp_equal);
  RUN_TEST(test_parse_zeroes_out_before_it_starts);
  RUN_TEST(test_page_keys);
  RUN_TEST(test_kind_member_use_matches_the_parser);
  RUN_TEST(test_code_and_kind_names);
  RUN_TEST(test_error_format);
  RUN_TEST(test_error_detail_texts);
  RUN_TEST(test_corpus_matches_expectations);
  return UNITY_END();
}
